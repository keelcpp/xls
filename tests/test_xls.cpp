#include "keel/xls.h"

#include "keel/format.h"
#include "keel/number.h"

namespace {

keel::i32 g_failures = 0;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            keel::eprintln("FAIL [line {}]: {}", __LINE__, #cond);                                 \
            ++g_failures;                                                                          \
        }                                                                                          \
    } while (0)

void test_xlsx_roundtrip_and_selector() {
    const keel::StringRef headers[] = {"Item", "Price", "Note"};
    keel::Array<keel::Array<keel::xls::WriteCell>> rows;

    keel::Array<keel::xls::WriteCell> r0;
    r0.push_back(keel::xls::WriteCell{false, 0.0, keel::String::from("Widget & Co")});
    r0.push_back(keel::xls::WriteCell{true, 42.5, keel::String{}});
    r0.push_back(keel::xls::WriteCell{false, 0.0, keel::String::from("<ok>")});
    rows.push_back(keel::move(r0));

    keel::Array<keel::xls::WriteCell> r1;
    r1.push_back(keel::xls::WriteCell{false, 0.0, keel::String::from("EmptyVal")});
    r1.push_back(keel::xls::WriteCell{true, keel::Limits<keel::f64>::quiet_nan(), keel::String{}});
    r1.push_back(keel::xls::WriteCell{false, 0.0, keel::String{}});
    rows.push_back(keel::move(r1));

    const keel::Array<keel::u8> bytes = keel::xls::write_xlsx(
        keel::ArrayRef<keel::StringRef>(headers, 3u),
        rows.as_ref(),
        "Inventory");
    CHECK(keel::xls::detect_format(bytes.as_ref()) == keel::xls::Format::OpenXmlXlsx);

    keel::xls::SheetSelector sel{};
    sel.name = "Inventory";
    const auto grid = keel::xls::read_workbook(bytes.as_ref(), sel);
    CHECK(grid.rows == 3u);
    CHECK(grid.cols == 3u);
    CHECK(grid.cells[0][0].is_string && grid.cells[0][0].text == "Item");
    CHECK(grid.cells[1][0].text == "Widget & Co");
    CHECK(!grid.cells[1][1].is_string && grid.cells[1][1].text == "42.5");
    CHECK(grid.cells[1][2].text == "<ok>");
    CHECK(!grid.cells[2][1].present);
}

void test_biff8_safety_and_detect() {
    const keel::u8 ole_hdr[8] = {0xD0u, 0xCFu, 0x11u, 0xE0u, 0xA1u, 0xB1u, 0x1Au, 0xE1u};
    CHECK(keel::xls::detect_format(keel::ByteRef(ole_hdr, 8u)) == keel::xls::Format::Biff8Xls);
    const keel::u8 garbage[4] = {1u, 2u, 3u, 4u};
    CHECK(keel::xls::detect_format(keel::ByteRef(garbage, 4u)) == keel::xls::Format::Unknown);
    const auto empty_grid = keel::xls::read_workbook(keel::ByteRef(ole_hdr, 8u));
    CHECK(empty_grid.rows == 0u && empty_grid.cols == 0u);
}

} // namespace

keel::i32 main() {
    test_xlsx_roundtrip_and_selector();
    test_biff8_safety_and_detect();
    if (g_failures == 0) {
        keel::println("keel_xls tests passed.");
        return 0;
    }
    return 1;
}
