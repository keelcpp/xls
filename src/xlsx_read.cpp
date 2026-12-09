#include "keel/xls/sheet.h"

#include "keel/compress.h"
#include "keel/format.h"
#include "keel/number.h"
#include "keel/utf8.h"

namespace keel::xls {

namespace {

[[nodiscard]] Allocator *resolve_alloc(Allocator *alloc) noexcept {
    return alloc ? alloc : default_allocator();
}

[[nodiscard]] String unescape_xml_str(StringRef s, Allocator *mr) {
    String out(mr);
    out.reserve(s.size());
    auto match_at = [&](usize pos, StringRef tok) noexcept -> bool {
        return pos + tok.size() <= s.size() && s.substr(pos, tok.size()) == tok;
    };
    for (usize i = 0u; i < s.size(); ++i) {
        if (s[i] == '&') {
            if (match_at(i, "&amp;"))  { out.push_back('&');  i += 4u; continue; }
            if (match_at(i, "&lt;"))   { out.push_back('<');  i += 3u; continue; }
            if (match_at(i, "&gt;"))   { out.push_back('>');  i += 3u; continue; }
            if (match_at(i, "&quot;")) { out.push_back('"');  i += 5u; continue; }
            if (match_at(i, "&apos;")) { out.push_back('\''); i += 5u; continue; }
        }
        out.push_back(s[i]);
    }
    return out;
}

} // namespace

SheetGrid read_xlsx(ByteRef bytes, const SheetSelector &sel, Allocator *alloc) {
    Allocator *mr = resolve_alloc(alloc);
    auto zr_res = compress::ZipReader::open(bytes, mr);
    if (zr_res.is_err()) {
        return SheetGrid(mr);
    }
    const auto &zr = zr_res.value();

    auto read_entry = [&](StringRef name) -> String {
        auto ex = zr.extract(name, compress::InflateOptions{}, mr);
        if (ex.is_err()) return String(mr);
        return String::from(
            StringRef(reinterpret_cast<const char *>(ex->data()), ex->size()), mr);
    };

    Array<String> sst(mr);
    const String sst_xml = read_entry("xl/sharedStrings.xml");
    if (!sst_xml.empty()) {
        usize pos = 0u;
        while (pos < sst_xml.size()) {
            const usize si_start = sst_xml.find("<si", pos);
            if (si_start == kInvalidIndex) break;
            const usize si_open_end = sst_xml.find('>', si_start);
            const usize si_close = sst_xml.find("</si>", si_start);
            if (si_open_end == kInvalidIndex || si_close == kInvalidIndex) break;
            String accum(mr);
            usize t_pos = si_open_end + 1u;
            while (t_pos < si_close) {
                const usize t_start = sst_xml.find("<t", t_pos);
                if (t_start == kInvalidIndex || t_start >= si_close) break;
                const char next_ch = (t_start + 2u < sst_xml.size()) ? sst_xml[t_start + 2u] : '\0';
                if (next_ch != '>' && next_ch != ' ' && next_ch != '/') {
                    t_pos = t_start + 2u;
                    continue;
                }
                const usize t_open_end = sst_xml.find('>', t_start);
                if (t_open_end == kInvalidIndex || t_open_end >= si_close) break;
                if (sst_xml[t_open_end - 1u] == '/') {
                    t_pos = t_open_end + 1u;
                    continue;
                }
                const usize t_close = sst_xml.find("</t>", t_open_end + 1u);
                if (t_close == kInvalidIndex || t_close > si_close) break;
                accum.append(unescape_xml_str(
                    sst_xml.substr(t_open_end + 1u, t_close - (t_open_end + 1u)), mr).as_ref());
                t_pos = t_close + 4u;
            }
            sst.push_back(keel::move(accum));
            pos = si_close + 5u;
        }
    }

    i32 sheet_idx = (sel.index_1based >= 1) ? sel.index_1based : 1;
    if (!sel.name.empty()) {
        const String wb_xml = read_entry("xl/workbook.xml");
        usize pos = 0u;
        i32 idx = 1;
        while (pos < wb_xml.size()) {
            const usize sh_start = wb_xml.find("<sheet ", pos);
            if (sh_start == kInvalidIndex) break;
            const usize sh_end = wb_xml.find('>', sh_start);
            if (sh_end == kInvalidIndex) break;
            const StringRef tag = wb_xml.substr(sh_start, sh_end - sh_start);
            const usize nm_pos = tag.find("name=\"");
            if (nm_pos != kInvalidIndex) {
                const usize nm_end = tag.find('"', nm_pos + 6u);
                if (nm_end != kInvalidIndex) {
                    const String nm = unescape_xml_str(tag.substr(nm_pos + 6u, nm_end - (nm_pos + 6u)), mr);
                    if (nm == sel.name) {
                        sheet_idx = idx;
                        break;
                    }
                }
            }
            ++idx;
            pos = sh_end + 1u;
        }
    }

    String ws_xml = read_entry(format_alloc(mr, "xl/worksheets/sheet{}.xml", sheet_idx));
    if (ws_xml.empty() && sheet_idx != 1) {
        ws_xml = read_entry("xl/worksheets/sheet1.xml");
    }
    if (ws_xml.empty()) {
        return SheetGrid(mr);
    }

    struct RawCell {
        usize r = 0u;
        usize c = 0u;
        bool is_str = false;
        String text;
    };
    Array<RawCell> cells(mr);
    usize max_r = 0u;
    usize max_c = 0u;
    usize pos = 0u;
    while (pos < ws_xml.size()) {
        const usize c_start = ws_xml.find("<c ", pos);
        if (c_start == kInvalidIndex) break;
        const usize c_open_end = ws_xml.find('>', c_start);
        if (c_open_end == kInvalidIndex) break;
        if (ws_xml[c_open_end - 1u] == '/') {
            pos = c_open_end + 1u;
            continue;
        }
        const usize c_close = ws_xml.find("</c>", c_open_end + 1u);
        if (c_close == kInvalidIndex) break;
        const StringRef open_tag = ws_xml.substr(c_start, c_open_end - c_start);
        const StringRef body = ws_xml.substr(c_open_end + 1u, c_close - (c_open_end + 1u));
        pos = c_close + 4u;

        auto get_attr = [&](StringRef attr) -> StringRef {
            const String key = format_alloc(mr, " {}=\"", attr);
            usize p = open_tag.find(key.as_ref());
            if (p == kInvalidIndex) return {};
            p += key.size();
            const usize e = open_tag.find('"', p);
            return (e == kInvalidIndex) ? StringRef{} : open_tag.substr(p, e - p);
        };
        const StringRef ref = get_attr("r");
        const StringRef t_attr = get_attr("t");
        if (ref.empty() || t_attr == "e") continue;

        usize col_num = 0u;
        usize row_num = 0u;
        usize k = 0u;
        while (k < ref.size() && is_ascii_alpha(ref[k])) {
            col_num = col_num * 26u + as<usize>(to_ascii_upper(ref[k]) - 'A' + 1);
            ++k;
        }
        while (k < ref.size() && is_ascii_digit(ref[k])) {
            row_num = row_num * 10u + as<usize>(ref[k] - '0');
            ++k;
        }
        if (col_num == 0u || row_num == 0u) continue;

        String val_text(mr);
        bool is_str = false;
        if (t_attr == "inlineStr") {
            const usize t_open = body.find("<t");
            if (t_open != kInvalidIndex) {
                const usize t_gt = body.find('>', t_open);
                const usize t_end = (t_gt != kInvalidIndex) ? body.find("</t>", t_gt) : kInvalidIndex;
                if (t_gt != kInvalidIndex && t_end != kInvalidIndex) {
                    val_text = unescape_xml_str(body.substr(t_gt + 1u, t_end - (t_gt + 1u)), mr);
                    is_str = true;
                }
            }
        } else {
            const usize v_open = body.find("<v>");
            usize v_body_start = (v_open != kInvalidIndex) ? (v_open + 3u) : kInvalidIndex;
            if (v_body_start == kInvalidIndex) {
                const usize v_tag = body.find("<v ");
                if (v_tag != kInvalidIndex) {
                    const usize v_gt = body.find('>', v_tag);
                    if (v_gt != kInvalidIndex && body[v_gt - 1u] != '/') {
                        v_body_start = v_gt + 1u;
                    }
                }
            }
            if (v_body_start == kInvalidIndex) continue;
            const usize v_close = body.find("</v>", v_body_start);
            if (v_close == kInvalidIndex) continue;
            const String raw_v = String::from(body.substr(v_body_start, v_close - v_body_start), mr);
            if (raw_v.empty()) continue;
            if (t_attr == "s") {
                StringRef raw_trim = raw_v.as_ref();
                while (!raw_trim.empty() && is_ascii_space(raw_trim[0])) raw_trim = raw_trim.substr(1u);
                while (!raw_trim.empty() && is_ascii_space(raw_trim.back())) {
                    raw_trim.remove_suffix(1u);
                }
                const auto parsed_opt = parse_i64(raw_trim);
                const i32 sidx = parsed_opt.is_ok() ? as<i32>(parsed_opt.value()) : -1;
                if (sidx >= 0 && as<usize>(sidx) < sst.size()) {
                    val_text = sst[as<usize>(sidx)].clone(mr);
                }
                is_str = true;
            } else {
                val_text = unescape_xml_str(raw_v.as_ref(), mr);
                is_str = (t_attr == "str");
            }
        }
        const usize r0 = row_num - 1u;
        const usize c0 = col_num - 1u;
        cells.push_back(RawCell{r0, c0, is_str, keel::move(val_text)});
        if (r0 + 1u > max_r) max_r = r0 + 1u;
        if (c0 + 1u > max_c) max_c = c0 + 1u;
    }

    SheetGrid grid(mr);
    grid.rows = max_r;
    grid.cols = max_c;
    grid.cells.reserve(max_r);
    for (usize r = 0u; r < max_r; ++r) {
        Array<Cell> row(mr);
        row.resize(max_c);
        grid.cells.push_back(keel::move(row));
    }
    for (usize i = 0u; i < cells.size(); ++i) {
        grid.cells[cells[i].r][cells[i].c] = Cell{true, cells[i].is_str, keel::move(cells[i].text)};
    }
    return grid;
}

} // namespace keel::xls
