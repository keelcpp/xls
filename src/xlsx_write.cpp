#include "keel/xls/sheet.h"

#include "keel/algo.h"
#include "keel/compress.h"
#include "keel/format.h"
#include "keel/math.h"

namespace keel::xls {

namespace {

[[nodiscard]] Allocator *resolve_alloc(Allocator *alloc) noexcept {
    return alloc ? alloc : default_allocator();
}

[[nodiscard]] String escape_xml_str(StringRef s, Allocator *mr) {
    String r(mr);
    r.reserve(s.size());
    for (usize i = 0u; i < s.size(); ++i) {
        const char c = s[i];
        if (c == '&') r.append("&amp;");
        else if (c == '<') r.append("&lt;");
        else if (c == '>') r.append("&gt;");
        else if (c == '"') r.append("&quot;");
        else r.push_back(c);
    }
    return r;
}

[[nodiscard]] String col_letters(usize c, Allocator *mr) {
    String s(mr);
    usize n = c + 1u;
    while (n > 0u) {
        const usize rem = (n - 1u) % 26u;
        s.push_back(as<char>(as<usize>('A') + rem));
        n = (n - 1u) / 26u;
    }
    keel::reverse(s.begin(), s.end());
    return s;
}

[[nodiscard]] ByteRef as_bytes(StringRef s) noexcept {
    return ByteRef(reinterpret_cast<const u8 *>(s.data()), s.size());
}

} // namespace

Format detect_format(ByteRef bytes) noexcept {
    if (bytes.size() >= 4u
        && bytes[0] == 0x50u && bytes[1] == 0x4Bu && bytes[2] == 0x03u && bytes[3] == 0x04u) {
        return Format::OpenXmlXlsx;
    }
    if (bytes.size() >= 8u
        && bytes[0] == 0xD0u && bytes[1] == 0xCFu && bytes[2] == 0x11u && bytes[3] == 0xE0u
        && bytes[4] == 0xA1u && bytes[5] == 0xB1u && bytes[6] == 0x1Au && bytes[7] == 0xE1u) {
        return Format::Biff8Xls;
    }
    return Format::Unknown;
}

SheetGrid read_workbook(ByteRef bytes, const SheetSelector &sel, Allocator *alloc) {
    const Format fmt = detect_format(bytes);
    if (fmt == Format::OpenXmlXlsx) return read_xlsx(bytes, sel, alloc);
    if (fmt == Format::Biff8Xls) return read_biff8(bytes, sel, alloc);
    return SheetGrid(resolve_alloc(alloc));
}

Array<u8> write_xlsx(
    ArrayRef<StringRef> headers,
    ArrayRef<Array<WriteCell>> rows,
    StringRef sheet_name,
    Allocator *alloc) {
    Allocator *mr = resolve_alloc(alloc);
    Array<String> shared(mr);
    auto add_shared = [&](StringRef s) -> usize {
        const usize idx = shared.size();
        shared.push_back(String::from(s, mr));
        return idx;
    };

    String sh(mr);
    sh.append("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
              "<worksheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\">"
              "<sheetData>");

    usize row_num = 1u;
    if (!headers.empty()) {
        sh.append("<row r=\"1\">");
        for (usize j = 0u; j < headers.size(); ++j) {
            const usize si = add_shared(headers[j]);
            format_into(sh, "<c r=\"{}1\" t=\"s\"><v>{}</v></c>", col_letters(j, mr), si);
        }
        sh.append("</row>");
        row_num = 2u;
    }

    for (usize r = 0u; r < rows.size(); ++r, ++row_num) {
        format_into(sh, "<row r=\"{}\">", row_num);
        const auto &row = rows[r];
        for (usize j = 0u; j < row.size(); ++j) {
            const WriteCell &cell = row[j];
            const String ref = format_alloc(mr, "{}{}", col_letters(j, mr), row_num);
            if (cell.is_number) {
                if (is_finite(cell.number)) {
                    format_into(sh, "<c r=\"{}\"><v>{:.15g}</v></c>", ref, cell.number);
                }
            } else if (!cell.text.empty()) {
                const usize si = add_shared(cell.text.as_ref());
                format_into(sh, "<c r=\"{}\" t=\"s\"><v>{}</v></c>", ref, si);
            }
        }
        sh.append("</row>");
    }
    sh.append("</sheetData></worksheet>");

    String ss(mr);
    format_into(ss,
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
        "<sst xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\" count=\"{}\" uniqueCount=\"{}\">",
        shared.size(), shared.size());
    for (usize i = 0u; i < shared.size(); ++i) {
        format_into(ss, "<si><t>{}</t></si>", escape_xml_str(shared[i].as_ref(), mr));
    }
    ss.append("</sst>");

    const StringRef safe_sheet = sheet_name.empty() ? StringRef("Sheet1") : sheet_name;
    const String wb_xml = format_alloc(mr,
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
        "<workbook xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\" "
        "xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\">"
        "<sheets><sheet name=\"{}\" sheetId=\"1\" r:id=\"rId1\"/></sheets></workbook>",
        escape_xml_str(safe_sheet, mr));

    compress::ZipWriter zw(mr);
    keel::discard(zw.add_file("[Content_Types].xml", as_bytes(
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
        "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
        "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
        "<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
        "<Override PartName=\"/xl/workbook.xml\" ContentType=\"application/vnd.openxmlformats-package.spreadsheetml.sheet.main+xml\"/>"
        "<Override PartName=\"/xl/worksheets/sheet1.xml\" ContentType=\"application/vnd.openxmlformats-package.spreadsheetml.worksheet+xml\"/>"
        "<Override PartName=\"/xl/styles.xml\" ContentType=\"application/vnd.openxmlformats-package.spreadsheetml.styles+xml\"/>"
        "<Override PartName=\"/xl/sharedStrings.xml\" ContentType=\"application/vnd.openxmlformats-package.spreadsheetml.sharedStrings+xml\"/>"
        "</Types>"), 0));
    keel::discard(zw.add_file("_rels/.rels", as_bytes(
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
        "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
        "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"xl/workbook.xml\"/>"
        "</Relationships>"), 0));
    keel::discard(zw.add_file("xl/workbook.xml", as_bytes(wb_xml.as_ref()), 0));
    keel::discard(zw.add_file("xl/_rels/workbook.xml.rels", as_bytes(
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
        "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
        "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet\" Target=\"worksheets/sheet1.xml\"/>"
        "<Relationship Id=\"rId2\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles\" Target=\"styles.xml\"/>"
        "<Relationship Id=\"rId3\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/sharedStrings\" Target=\"sharedStrings.xml\"/>"
        "</Relationships>"), 0));
    keel::discard(zw.add_file("xl/styles.xml", as_bytes(
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
        "<styleSheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\">"
        "<fonts count=\"1\"><font><sz val=\"11\"/><name val=\"Calibri\"/></font></fonts>"
        "<fills count=\"1\"><fill><patternFill patternType=\"none\"/></fill></fills>"
        "<borders count=\"1\"><border><left/><right/><top/><bottom/><diagonal/></border></borders>"
        "<cellStyleXfs count=\"1\"><xf numFmtId=\"0\" fontId=\"0\" fillId=\"0\" borderId=\"0\"/></cellStyleXfs>"
        "<cellXfs count=\"1\"><xf numFmtId=\"0\" fontId=\"0\" fillId=\"0\" borderId=\"0\" xfId=\"0\"/></cellXfs>"
        "</styleSheet>"), 0));
    keel::discard(zw.add_file("xl/sharedStrings.xml", as_bytes(ss.as_ref()), 6));
    keel::discard(zw.add_file("xl/worksheets/sheet1.xml", as_bytes(sh.as_ref()), 6));
    return zw.finish();
}

} // namespace keel::xls
