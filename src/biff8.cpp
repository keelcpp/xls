#include "keel/xls/sheet.h"

#include "keel/format.h"
#include "keel/memory.h"
#include "keel/utf8.h"

namespace keel::xls {

namespace {

[[nodiscard]] Allocator *resolve_alloc(Allocator *alloc) noexcept {
    return alloc ? alloc : default_allocator();
}

[[nodiscard]] u16 rd16(const u8 *p, usize sz, usize off) noexcept {
    if (off + 2u > sz) return 0u;
    return as<u16>(as<u16>(p[off]) | (as<u16>(p[off + 1u]) << 8u));
}

[[nodiscard]] u32 rd32(const u8 *p, usize sz, usize off) noexcept {
    if (off + 4u > sz) return 0u;
    return as<u32>(p[off])
         | (as<u32>(p[off + 1u]) << 8u)
         | (as<u32>(p[off + 2u]) << 16u)
         | (as<u32>(p[off + 3u]) << 24u);
}

[[nodiscard]] f64 rd64f(const u8 *p, usize sz, usize off) noexcept {
    if (off + 8u > sz) return 0.0;
    f64 v = 0.0;
    mem_copy(&v, p + off, 8u);
    return v;
}

[[nodiscard]] f64 decode_rk(u32 rk) noexcept {
    f64 val = 0.0;
    if ((rk & 2u) != 0u) {
        const i32 iv = as<i32>(rk) >> 2;
        val = as<f64>(iv);
    } else {
        const u64 bits = as<u64>(rk & 0xFFFFFFFCu) << 32u;
        mem_copy(&val, &bits, 8u);
    }
    if ((rk & 1u) != 0u) {
        val /= 100.0;
    }
    return val;
}

void append_utf8_cp(String &dst, u16 cp) {
    if (cp < 0x80u) {
        dst.push_back(as<char>(cp));
    } else if (cp < 0x800u) {
        dst.push_back(as<char>(0xC0u | (cp >> 6u)));
        dst.push_back(as<char>(0x80u | (cp & 0x3Fu)));
    } else {
        dst.push_back(as<char>(0xE0u | (cp >> 12u)));
        dst.push_back(as<char>(0x80u | ((cp >> 6u) & 0x3Fu)));
        dst.push_back(as<char>(0x80u | (cp & 0x3Fu)));
    }
}

} // namespace

SheetGrid read_biff8(ByteRef bytes, const SheetSelector &sel, Allocator *alloc) {
    Allocator *mr = resolve_alloc(alloc);
    SheetGrid empty(mr);
    if (bytes.size() < 512u) return empty;
    const u8 *raw = bytes.data();

    const u16 sec_shift = rd16(raw, bytes.size(), 30u);
    const u16 mini_shift = rd16(raw, bytes.size(), 32u);
    if (sec_shift < 9u || sec_shift > 16u) return empty;
    const usize sec_sz = usize{1u} << sec_shift;
    const usize mini_sz = (mini_shift >= 4u && mini_shift <= 10u) ? (usize{1u} << mini_shift) : 64u;
    const u32 dir_start = rd32(raw, bytes.size(), 48u);
    const u32 mini_cutoff = rd32(raw, bytes.size(), 56u);
    const u32 mini_fat_start = rd32(raw, bytes.size(), 60u);
    const u32 difat_start = rd32(raw, bytes.size(), 68u);
    const u32 difat_count = rd32(raw, bytes.size(), 72u);

    constexpr u32 kEndOfChain = 0xFFFFFFFEu;
    constexpr u32 kFreeSect = 0xFFFFFFFFu;
    auto sec_off = [&](u32 sec) noexcept -> usize {
        return (as<usize>(sec) + 1u) * sec_sz;
    };

    Array<u32> fat_secs(mr);
    for (usize i = 0u; i < 109u; ++i) {
        const u32 s = rd32(raw, bytes.size(), 76u + i * 4u);
        if (s >= 0xFFFFFFFCu) break;
        fat_secs.push_back(s);
    }
    u32 d_sec = difat_start;
    for (u32 di = 0u; di < difat_count && d_sec < 0xFFFFFFFCu; ++di) {
        const usize off = sec_off(d_sec);
        if (off + sec_sz > bytes.size()) break;
        const usize n_ent = sec_sz / 4u - 1u;
        for (usize i = 0u; i < n_ent; ++i) {
            const u32 s = rd32(raw, bytes.size(), off + i * 4u);
            if (s < 0xFFFFFFFCu) fat_secs.push_back(s);
        }
        d_sec = rd32(raw, bytes.size(), off + n_ent * 4u);
    }

    Array<u32> fat(mr);
    fat.reserve(fat_secs.size() * (sec_sz / 4u));
    for (usize fi = 0u; fi < fat_secs.size(); ++fi) {
        const usize off = sec_off(fat_secs[fi]);
        if (off + sec_sz > bytes.size()) break;
        for (usize i = 0u; i < sec_sz / 4u; ++i) {
            fat.push_back(rd32(raw, bytes.size(), off + i * 4u));
        }
    }

    auto read_fat_stream = [&](u32 start_sec, usize max_len) -> Array<u8> {
        Array<u8> out(mr);
        u32 cur = start_sec;
        usize guard = 0u;
        const usize max_hops = fat.size() + 1u;
        while (cur < 0xFFFFFFFCu && cur < fat.size() && guard++ < max_hops) {
            const usize off = sec_off(cur);
            if (off + sec_sz > bytes.size()) break;
            const usize old_sz = out.size();
            const usize take = (max_len > 0u && old_sz + sec_sz > max_len) ? (max_len - old_sz) : sec_sz;
            out.resize(old_sz + take);
            mem_copy(out.data() + old_sz, raw + off, take);
            if (max_len > 0u && out.size() >= max_len) break;
            cur = fat[cur];
        }
        return out;
    };

    const Array<u8> dir = read_fat_stream(dir_start, 0u);
    u32 wb_start = kEndOfChain;
    u32 wb_size = 0u;
    u32 root_start = kEndOfChain;
    u32 root_size = 0u;
    for (usize off = 0u; off + 128u <= dir.size(); off += 128u) {
        const u16 nlen = rd16(dir.data(), dir.size(), off + 64u);
        const u8 etype = dir[off + 66u];
        if (nlen < 2u || nlen > 64u) continue;
        String name(mr);
        for (usize k = 0u; k + 2u < nlen; k += 2u) {
            const u16 ch = rd16(dir.data(), dir.size(), off + k);
            if (ch == 0u) break;
            name.push_back(ch < 128u ? as<char>(ch) : '?');
        }
        const u32 s_start = rd32(dir.data(), dir.size(), off + 116u);
        const u32 s_size = rd32(dir.data(), dir.size(), off + 120u);
        if (etype == 5u) {
            root_start = s_start;
            root_size = s_size;
        } else if (etype == 2u && name.as_ref().is_one_of_ignore_ascii_case({"Workbook", "Book"})) {
            wb_start = s_start;
            wb_size = s_size;
        }
    }
    if (wb_start == kEndOfChain || wb_start == kFreeSect || wb_size == 0u) return empty;

    Array<u8> wb(mr);
    if (wb_size < mini_cutoff && root_start < 0xFFFFFFFCu && mini_fat_start < 0xFFFFFFFCu) {
        const Array<u8> mini_fat_bytes = read_fat_stream(mini_fat_start, 0u);
        const Array<u8> mini_stream = read_fat_stream(root_start, root_size);
        Array<u32> mini_fat(mr);
        for (usize i = 0u; i + 4u <= mini_fat_bytes.size(); i += 4u) {
            mini_fat.push_back(rd32(mini_fat_bytes.data(), mini_fat_bytes.size(), i));
        }
        u32 cur = wb_start;
        usize guard = 0u;
        while (cur < 0xFFFFFFFCu && cur < mini_fat.size() && guard++ < mini_fat.size() + 1u) {
            const usize off = as<usize>(cur) * mini_sz;
            if (off + mini_sz > mini_stream.size()) break;
            const usize old_sz = wb.size();
            const usize take = (old_sz + mini_sz > wb_size) ? (wb_size - old_sz) : mini_sz;
            wb.resize(old_sz + take);
            mem_copy(wb.data() + old_sz, mini_stream.data() + off, take);
            if (wb.size() >= wb_size) break;
            cur = mini_fat[cur];
        }
    } else {
        wb = read_fat_stream(wb_start, wb_size);
    }
    if (wb.size() < 4u) return empty;

    struct SheetInfo {
        u32 bof_off = 0u;
        String name;
    };
    Array<SheetInfo> sheets(mr);
    Array<String> sst(mr);

    usize pos = 0u;
    while (pos + 4u <= wb.size()) {
        const u16 rec_id = rd16(wb.data(), wb.size(), pos);
        const u16 rec_len = rd16(wb.data(), wb.size(), pos + 2u);
        const usize body = pos + 4u;
        if (body + rec_len > wb.size()) break;
        if (rec_id == 0x000Au) break;
        if (rec_id == 0x0085u && rec_len >= 8u) {
            SheetInfo si{0u, String(mr)};
            si.bof_off = rd32(wb.data(), wb.size(), body);
            const u8 cch = wb[body + 6u];
            const u8 flags = wb[body + 7u];
            const bool is_utf16 = (flags & 1u) != 0u;
            usize p = body + 8u;
            for (usize k = 0u; k < cch; ++k) {
                if (is_utf16) {
                    if (p + 2u > body + rec_len) break;
                    append_utf8_cp(si.name, rd16(wb.data(), wb.size(), p));
                    p += 2u;
                } else {
                    if (p + 1u > body + rec_len) break;
                    append_utf8_cp(si.name, wb[p++]);
                }
            }
            sheets.push_back(keel::move(si));
        } else if (rec_id == 0x00FCu && rec_len >= 8u) {
            struct Chunk { usize off; usize len; };
            Array<Chunk> chunks(mr);
            chunks.push_back(Chunk{body, rec_len});
            usize scan = body + rec_len;
            while (scan + 4u <= wb.size()) {
                const u16 cid = rd16(wb.data(), wb.size(), scan);
                const u16 clen = rd16(wb.data(), wb.size(), scan + 2u);
                if (cid != 0x003Cu || scan + 4u + clen > wb.size()) break;
                chunks.push_back(Chunk{scan + 4u, clen});
                scan += 4u + clen;
            }
            const u32 unique_count = rd32(wb.data(), wb.size(), body + 4u);
            usize ci = 0u;
            usize co = 8u;
            auto ensure_byte = [&]() -> bool {
                while (ci < chunks.size() && co >= chunks[ci].len) {
                    ++ci;
                    co = 0u;
                }
                return ci < chunks.size();
            };
            auto get_u8 = [&]() -> u8 {
                if (!ensure_byte()) return 0u;
                return wb[chunks[ci].off + co++];
            };
            auto get_u16 = [&]() -> u16 {
                const u8 lo = get_u8();
                const u8 hi = get_u8();
                return as<u16>(as<u16>(lo) | (as<u16>(hi) << 8u));
            };
            auto get_u32 = [&]() -> u32 {
                const u32 a = get_u8();
                const u32 b = get_u8();
                const u32 c = get_u8();
                const u32 d = get_u8();
                return a | (b << 8u) | (c << 16u) | (d << 24u);
            };
            auto skip_bytes = [&](usize n) {
                while (n > 0u && ensure_byte()) {
                    const usize avail = chunks[ci].len - co;
                    const usize step = keel::min(avail, n);
                    co += step;
                    n -= step;
                }
            };
            for (u32 s_idx = 0u; s_idx < unique_count && ensure_byte(); ++s_idx) {
                const u16 cch = get_u16();
                const u8 flags = get_u8();
                bool is_utf16 = (flags & 0x01u) != 0u;
                const bool has_ext = (flags & 0x04u) != 0u;
                const bool has_rich = (flags & 0x08u) != 0u;
                const u16 rich_runs = has_rich ? get_u16() : 0u;
                const u32 ext_len = has_ext ? get_u32() : 0u;
                String str(mr);
                usize rem = cch;
                while (rem > 0u && ci < chunks.size()) {
                    if (co >= chunks[ci].len) {
                        ++ci;
                        co = 0u;
                        if (ci >= chunks.size()) break;
                        const u8 cflag = wb[chunks[ci].off + co++];
                        is_utf16 = (cflag & 0x01u) != 0u;
                    }
                    if (is_utf16) {
                        if (co + 2u > chunks[ci].len) { co = chunks[ci].len; continue; }
                        append_utf8_cp(str, rd16(wb.data(), wb.size(), chunks[ci].off + co));
                        co += 2u;
                    } else {
                        append_utf8_cp(str, wb[chunks[ci].off + co]);
                        ++co;
                    }
                    --rem;
                }
                if (rich_runs > 0u) skip_bytes(as<usize>(rich_runs) * 4u);
                if (ext_len > 0u) skip_bytes(as<usize>(ext_len));
                sst.push_back(keel::move(str));
            }
            pos = scan;
            continue;
        }
        pos = body + rec_len;
    }

    usize chosen = 0u;
    if (!sel.name.empty()) {
        String want = String::from(sel.name, mr);
        want.to_ascii_lower_in_place();
        for (usize i = 0u; i < sheets.size(); ++i) {
            String cand = sheets[i].name.clone(mr);
            cand.to_ascii_lower_in_place();
            if (cand == want) {
                chosen = i;
                break;
            }
        }
    } else if (sel.index_1based >= 1 && as<usize>(sel.index_1based) <= sheets.size()) {
        chosen = as<usize>(sel.index_1based - 1);
    }
    if (sheets.empty() || sheets[chosen].bof_off >= wb.size()) return empty;

    struct RawCell {
        usize r = 0u;
        usize c = 0u;
        bool is_str = false;
        String text;
    };
    Array<RawCell> cells(mr);
    usize max_r = 0u;
    usize max_c = 0u;
    auto push_num = [&](usize r, usize c, f64 v) {
        RawCell rc;
        rc.r = r;
        rc.c = c;
        rc.is_str = false;
        rc.text = format_alloc(mr, "{:.17g}", v);
        cells.push_back(keel::move(rc));
        max_r = keel::max(max_r, r + 1u);
        max_c = keel::max(max_c, c + 1u);
    };
    auto push_str = [&](usize r, usize c, StringRef s) {
        RawCell rc;
        rc.r = r;
        rc.c = c;
        rc.is_str = true;
        rc.text = String::from(s, mr);
        cells.push_back(keel::move(rc));
        max_r = keel::max(max_r, r + 1u);
        max_c = keel::max(max_c, c + 1u);
    };

    pos = sheets[chosen].bof_off;
    i32 bof_depth = 0;
    bool pending_formula_str = false;
    usize formula_r = 0u;
    usize formula_c = 0u;
    while (pos + 4u <= wb.size()) {
        const u16 rec_id = rd16(wb.data(), wb.size(), pos);
        const u16 rec_len = rd16(wb.data(), wb.size(), pos + 2u);
        const usize body = pos + 4u;
        if (body + rec_len > wb.size()) break;
        if (rec_id == 0x0809u) {
            ++bof_depth;
        } else if (rec_id == 0x000Au) {
            --bof_depth;
            if (bof_depth <= 0) break;
        } else if (bof_depth == 1) {
            if (rec_id == 0x0203u && rec_len >= 14u) {
                push_num(rd16(wb.data(), wb.size(), body),
                         rd16(wb.data(), wb.size(), body + 2u),
                         rd64f(wb.data(), wb.size(), body + 6u));
                pending_formula_str = false;
            } else if (rec_id == 0x027Eu && rec_len >= 10u) {
                push_num(rd16(wb.data(), wb.size(), body),
                         rd16(wb.data(), wb.size(), body + 2u),
                         decode_rk(rd32(wb.data(), wb.size(), body + 6u)));
                pending_formula_str = false;
            } else if (rec_id == 0x00BDu && rec_len >= 6u) {
                const usize r = rd16(wb.data(), wb.size(), body);
                const usize c_first = rd16(wb.data(), wb.size(), body + 2u);
                const usize n_cols = (rec_len - 6u) / 6u;
                for (usize k = 0u; k < n_cols; ++k) {
                    const u32 rk = rd32(wb.data(), wb.size(), body + 4u + k * 6u + 2u);
                    push_num(r, c_first + k, decode_rk(rk));
                }
                pending_formula_str = false;
            } else if (rec_id == 0x00FDu && rec_len >= 10u) {
                const usize r = rd16(wb.data(), wb.size(), body);
                const usize c = rd16(wb.data(), wb.size(), body + 2u);
                const u32 idx = rd32(wb.data(), wb.size(), body + 6u);
                if (idx < sst.size()) push_str(r, c, sst[idx].as_ref());
                pending_formula_str = false;
            } else if ((rec_id == 0x0204u || rec_id == 0x00D6u) && rec_len >= 9u) {
                const usize r = rd16(wb.data(), wb.size(), body);
                const usize c = rd16(wb.data(), wb.size(), body + 2u);
                const u16 cch = rd16(wb.data(), wb.size(), body + 6u);
                const u8 flg = wb[body + 8u];
                const bool is_utf16 = (flg & 1u) != 0u;
                String s(mr);
                usize p = body + 9u;
                for (usize k = 0u; k < cch; ++k) {
                    if (is_utf16) {
                        if (p + 2u > body + rec_len) break;
                        append_utf8_cp(s, rd16(wb.data(), wb.size(), p));
                        p += 2u;
                    } else {
                        if (p + 1u > body + rec_len) break;
                        append_utf8_cp(s, wb[p++]);
                    }
                }
                push_str(r, c, s.as_ref());
                pending_formula_str = false;
            } else if (rec_id == 0x0006u && rec_len >= 14u) {
                const usize r = rd16(wb.data(), wb.size(), body);
                const usize c = rd16(wb.data(), wb.size(), body + 2u);
                if (wb[body + 12u] == 0xFFu && wb[body + 13u] == 0xFFu) {
                    if (wb[body + 6u] == 0u) {
                        pending_formula_str = true;
                        formula_r = r;
                        formula_c = c;
                    } else if (wb[body + 6u] == 1u) {
                        push_num(r, c, wb[body + 8u] != 0u ? 1.0 : 0.0);
                        pending_formula_str = false;
                    } else {
                        pending_formula_str = false;
                    }
                } else {
                    push_num(r, c, rd64f(wb.data(), wb.size(), body + 6u));
                    pending_formula_str = false;
                }
            } else if (rec_id == 0x0207u && pending_formula_str && rec_len >= 3u) {
                const u16 cch = rd16(wb.data(), wb.size(), body);
                const u8 flg = wb[body + 2u];
                const bool is_utf16 = (flg & 1u) != 0u;
                String s(mr);
                usize p = body + 3u;
                for (usize k = 0u; k < cch; ++k) {
                    if (is_utf16) {
                        if (p + 2u > body + rec_len) break;
                        append_utf8_cp(s, rd16(wb.data(), wb.size(), p));
                        p += 2u;
                    } else {
                        if (p + 1u > body + rec_len) break;
                        append_utf8_cp(s, wb[p++]);
                    }
                }
                push_str(formula_r, formula_c, s.as_ref());
                pending_formula_str = false;
            } else if (rec_id == 0x0205u && rec_len >= 8u) {
                if (wb[body + 7u] == 0u) {
                    push_num(rd16(wb.data(), wb.size(), body),
                             rd16(wb.data(), wb.size(), body + 2u),
                             wb[body + 6u] != 0u ? 1.0 : 0.0);
                }
                pending_formula_str = false;
            } else {
                pending_formula_str = false;
            }
        }
        pos = body + rec_len;
    }

    SheetGrid grid(mr);
    grid.rows = max_r;
    grid.cols = max_c;
    grid.cells.resize(max_r);
    for (usize r = 0u; r < max_r; ++r) {
        grid.cells[r].resize(max_c);
    }
    for (usize i = 0u; i < cells.size(); ++i) {
        auto &dst = grid.cells[cells[i].r][cells[i].c];
        dst.present = true;
        dst.is_string = cells[i].is_str;
        dst.text = keel::move(cells[i].text);
    }
    return grid;
}

} // namespace keel::xls
