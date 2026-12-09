# keel::xls

Zero-STL C++20 spreadsheet reader and writer for binary OLE2/CFBF BIFF8 (`.xls`) and OpenXML (`.xlsx`) workbooks, built on [`keel`](https://github.com/keelcpp/keel) and [`keel::compress`](https://github.com/keelcpp/compress).

## SAST Tools

[![PVS-Studio](https://img.shields.io/badge/PVS--Studio-SAST%20Verified-01a8e5?style=for-the-badge)](https://pvs-studio.com/pvs-studio/?utm_source=website&utm_medium=github&utm_campaign=open_source)

[PVS-Studio](https://pvs-studio.com/pvs-studio/?utm_source=website&utm_medium=github&utm_campaign=open_source) - static code analyzer for Enterprise (C, C++, C#, Go, and Java) and Web (JS and TS) development.

## Features

- **Zero STL / `-fno-exceptions -fno-rtti` compatible**: Public headers (`keel/xls.h`, `keel/xls/sheet.h`) use only `keel` primitives and explicit `keel::Allocator*`.
- **Container Detection (`detect_format`)**: Identifies `Format::Biff8Xls` (OLE2/CFBF) and `Format::OpenXmlXlsx` (`PK\x03\x04` ZIP) byte buffers.
- **Workbook Readers (`read_biff8`, `read_xlsx`, `read_workbook`)**: Decodes worksheets into a rectangular `SheetGrid` (`rows`, `cols`, `cells[row][col]`) selected via `SheetSelector` by worksheet name or 1-based index.
- **OpenXML Writer (`write_xlsx`)**: Serializes column headers and `WriteCell` rows (numeric or shared-string entries) into a compressed `.xlsx` workbook buffer.

## Build & Test

Target: `keel_xls` (alias `keel::xls`), tests: `test_xls` and `test_header_purity`.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DKEEL_XLS_BUILD_TESTS=ON
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

## License

Zero-Clause BSD ([0BSD](LICENSE)).
