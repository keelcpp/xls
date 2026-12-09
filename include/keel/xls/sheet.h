#pragma once

#include "keel/array.h"
#include "keel/core.h"
#include "keel/memory.h"
#include "keel/ref.h"
#include "keel/string.h"

namespace keel::xls {

/// Recognized binary or OpenXML workbook container format.
enum class Format : u8 {
    Unknown = 0u,
    Biff8Xls = 1u,
    OpenXmlXlsx = 2u,
};

/// Single decoded cell read from a worksheet.
struct Cell {
    bool present = false;
    bool is_string = false;
    String text;
};

/// Rectangular cell grid (`cells[row][col]`) decoded from one worksheet.
struct SheetGrid {
    usize rows = 0u;
    usize cols = 0u;
    Array<Array<Cell>> cells;

    SheetGrid() noexcept = default;
    explicit SheetGrid(Allocator *alloc) noexcept : cells(alloc) {}
};

/// Target worksheet selector (by name when non-empty, else 1-based index).
struct SheetSelector {
    StringRef name{};
    i32 index_1based = 1;
};

/// Input cell descriptor for `write_xlsx`.
struct WriteCell {
    bool is_number = false;
    f64 number = 0.0;
    String text;
};

/// Detect workbook container signature (`PK\x03\x04` or OLE2/CFBF).
[[nodiscard]] Format detect_format(ByteRef bytes) noexcept;

/// Read a worksheet grid from a binary OLE2/CFBF + BIFF8 `.xls` buffer.
[[nodiscard]] SheetGrid read_biff8(
    ByteRef bytes,
    const SheetSelector &sel = {},
    Allocator *alloc = nullptr);

/// Read a worksheet grid from an OpenXML `.xlsx` ZIP archive buffer.
[[nodiscard]] SheetGrid read_xlsx(
    ByteRef bytes,
    const SheetSelector &sel = {},
    Allocator *alloc = nullptr);

/// Auto-detect `.xls` vs `.xlsx` and decode the requested worksheet grid.
[[nodiscard]] SheetGrid read_workbook(
    ByteRef bytes,
    const SheetSelector &sel = {},
    Allocator *alloc = nullptr);

/// Serialize column headers and cell rows into a compressed `.xlsx` workbook buffer.
[[nodiscard]] Array<u8> write_xlsx(
    ArrayRef<StringRef> headers,
    ArrayRef<Array<WriteCell>> rows,
    StringRef sheet_name = "Sheet1",
    Allocator *alloc = nullptr);

} // namespace keel::xls
