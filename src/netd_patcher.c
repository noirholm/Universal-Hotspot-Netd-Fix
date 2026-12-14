#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    uint64_t off;
    uint64_t va;
    uint64_t filesz;
    uint32_t flags;
} PtLoad;

static uint32_t rd32(const uint8_t *b, size_t off) {
    uint32_t v;
    memcpy(&v, b + off, 4);
    return v;
}

static void wr32(uint8_t *b, size_t off, uint32_t v) {
    memcpy(b + off, &v, 4);
}

static uint64_t rd64(const uint8_t *b, size_t off) {
    uint64_t v;
    memcpy(&v, b + off, 8);
    return v;
}

static uint16_t rd16(const uint8_t *b, size_t off) {
    uint16_t v;
    memcpy(&v, b + off, 2);
    return v;
}

static int off_to_va(const PtLoad *segs, int n, uint64_t off, uint64_t *va) {
    for (int i = 0; i < n; i++) {
        if (off >= segs[i].off && off < segs[i].off + segs[i].filesz) {
            *va = segs[i].va + (off - segs[i].off);
            return 1;
        }
    }
    return 0;
}

static int va_to_off(const PtLoad *segs, int n, uint64_t va, uint64_t *off) {
    for (int i = 0; i < n; i++) {
        if (va >= segs[i].va && va < segs[i].va + segs[i].filesz) {
            *off = segs[i].off + (va - segs[i].va);
            return 1;
        }
    }
    return 0;
}

static int find_str(const uint8_t *buf, size_t len, const char *s, size_t *out_off) {
    size_t slen = strlen(s);
    if (slen == 0 || len < slen) return 0;
    for (size_t i = 0; i <= len - slen; i++) {
        if (memcmp(buf + i, s, slen) == 0 && (i + slen == len || buf[i + slen] == '\0')) {
            *out_off = i;
            return 1;
        }
    }
    return 0;
}

static int decode_adrp_add(const uint8_t *buf, size_t len, uint64_t off, uint64_t pc, uint64_t *out_va) {
    if (off + 8 > len) return 0;
    uint32_t w = rd32(buf, off);
    if ((w & 0x9F000000u) != 0x90000000u) return 0;
    uint32_t rd = w & 0x1Fu;
    int64_t imm = (int64_t)((((w >> 5) & 0x7FFFFu) << 2) | ((w >> 29) & 0x3u));
    if (imm & (1LL << 20)) imm -= (1LL << 21);
    uint64_t page = (pc & ~0xFFFULL) + (uint64_t)(imm << 12);
    uint32_t nxt = rd32(buf, off + 4);
    if (((nxt & 0xFF800000u) != 0x91000000u && (nxt & 0xFF800000u) != 0x11000000u)) return 0;
    if (((nxt >> 5) & 0x1Fu) != rd) return 0;
    uint32_t imm12 = (nxt >> 10) & 0xFFFu;
    if ((nxt >> 22) & 1u) imm12 <<= 12;
    *out_va = page + imm12;
    return 1;
}

static uint32_t encode_b(uint64_t from_va, uint64_t to_va) {
    int64_t diff = (int64_t)(to_va - from_va) / 4;
    return 0x14000000u | ((uint32_t)diff & 0x03FFFFFFu);
}

static int decode_tbz_tbnz(uint32_t w, uint64_t pc, int *is_tbnz, uint32_t *reg, uint32_t *bit, uint64_t *target) {
    if ((w & 0x7E000000u) != 0x36000000u) return 0;
    *is_tbnz = (w & 0x01000000u) != 0;
    *reg = w & 0x1Fu;
    *bit = ((w >> 31) << 5) | ((w >> 19) & 0x1Fu);
    int64_t off = (w >> 5) & 0x3FFFu;
    if (off & (1LL << 13)) off -= (1LL << 14);
    *target = pc + (uint64_t)(off * 4);
    return 1;
}

static int decode_b(uint32_t w, uint64_t pc, uint64_t *target) {
    if ((w & 0xFC000000u) != 0x14000000u) return 0;
    int64_t off = w & 0x03FFFFFFu;
    if (off & (1LL << 25)) off -= (1LL << 26);
    *target = pc + (uint64_t)(off * 4);
    return 1;
}

static uint32_t crc32_buf(const uint8_t *data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
        }
    }
    return ~crc;
}

static uint8_t *read_all(const char *path, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0 || sz > 64 * 1024 * 1024) { fclose(f); return NULL; }
    uint8_t *b = (uint8_t *)malloc((size_t)sz + 1);
    if (!b || (sz > 0 && fread(b, 1, (size_t)sz, f) != (size_t)sz)) {
        fclose(f); free(b); return NULL;
    }
    fclose(f);
    *out_len = (size_t)sz;
    return b;
}

static int export_zip(const char *netd_path, const char *guide_path, const char *out_zip) {
    size_t l1 = 0, l2 = 0;
    uint8_t *d1 = read_all(netd_path, &l1);
    uint8_t *d2 = read_all(guide_path, &l2);
    if (!d1 || !d2) {
        free(d1); free(d2);
        fprintf(stderr, "ERROR: cannot read input files for export\n");
        return 1;
    }

    const char *names[2] = { "netd", "ROM_IMPLANT_GUIDE.txt" };
    const uint8_t *datas[2] = { d1, d2 };
    uint32_t lens[2] = { (uint32_t)l1, (uint32_t)l2 };
    uint32_t crcs[2] = { crc32_buf(d1, l1), crc32_buf(d2, l2) };
    uint32_t offsets[2] = { 0, 0 };

    FILE *out = fopen(out_zip, "wb");
    if (!out) {
        free(d1); free(d2);
        fprintf(stderr, "ERROR: cannot open %s for writing\n", out_zip);
        return 1;
    }

    for (int i = 0; i < 2; i++) {
        offsets[i] = (uint32_t)ftell(out);
        uint16_t nlen = (uint16_t)strlen(names[i]);
        uint8_t lfh[30] = {
            0x50, 0x4b, 0x03, 0x04, 20, 0, 0, 0, 0, 0, 0, 0, 0, 0,
            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
        };
        wr32(lfh, 14, crcs[i]);
        wr32(lfh, 18, lens[i]);
        wr32(lfh, 22, lens[i]);
        lfh[26] = (uint8_t)(nlen & 0xFF);
        lfh[27] = (uint8_t)(nlen >> 8);
        fwrite(lfh, 1, 30, out);
        fwrite(names[i], 1, nlen, out);
        if (lens[i] > 0) fwrite(datas[i], 1, lens[i], out);
    }

    uint32_t cd_off = (uint32_t)ftell(out);
    for (int i = 0; i < 2; i++) {
        uint16_t nlen = (uint16_t)strlen(names[i]);
        uint8_t cdh[46];
        memset(cdh, 0, sizeof(cdh));
        cdh[0] = 0x50; cdh[1] = 0x4b; cdh[2] = 0x01; cdh[3] = 0x02;
        cdh[4] = 20; cdh[6] = 20;
        wr32(cdh, 16, crcs[i]);
        wr32(cdh, 20, lens[i]);
        wr32(cdh, 24, lens[i]);
        cdh[28] = (uint8_t)(nlen & 0xFF);
        cdh[29] = (uint8_t)(nlen >> 8);
        wr32(cdh, 42, offsets[i]);
        fwrite(cdh, 1, 46, out);
        fwrite(names[i], 1, nlen, out);
    }

    uint32_t cd_size = (uint32_t)ftell(out) - cd_off;
    uint8_t eocd[22];
    memset(eocd, 0, sizeof(eocd));
    eocd[0] = 0x50; eocd[1] = 0x4b; eocd[2] = 0x05; eocd[3] = 0x06;
    eocd[8] = 2; eocd[10] = 2;
    wr32(eocd, 12, cd_size);
    wr32(eocd, 16, cd_off);
    fwrite(eocd, 1, 22, out);

    fclose(out);
    free(d1); free(d2);
    printf("EXPORTED=%s\n", out_zip);
    return 0;
}

int main(int argc, char **argv) {
    int mode_patch = 0;
    const char *in_path = NULL;
    const char *out_path = NULL;

    if (argc == 5 && strcmp(argv[1], "--export-zip") == 0) {
        return export_zip(argv[2], argv[3], argv[4]);
    } else if (argc == 3 && strcmp(argv[1], "--check") == 0) {
        mode_patch = 0;
        in_path = argv[2];
    } else if (argc == 4 && strcmp(argv[1], "--patch") == 0) {
        mode_patch = 1;
        in_path = argv[2];
        out_path = argv[3];
    } else {
        fprintf(stderr, "Usage: %s --check <netd> | --patch <in_netd> <out_netd> | --export-zip <netd> <guide.txt> <out.zip>\n", argv[0]);
        return 1;
    }

    FILE *f = fopen(in_path, "rb");
    if (!f) {
        fprintf(stderr, "ERROR: cannot open %s\n", in_path);
        return 1;
    }
    fseek(f, 0, SEEK_END);
    long fsz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (fsz < 64 || fsz > 32 * 1024 * 1024) {
        fclose(f);
        fprintf(stderr, "ERROR: invalid file size\n");
        return 2;
    }
    size_t len = (size_t)fsz;
    uint8_t *buf = (uint8_t *)malloc(len);
    if (!buf || fread(buf, 1, len, f) != len) {
        fclose(f);
        free(buf);
        fprintf(stderr, "ERROR: read failed\n");
        return 1;
    }
    fclose(f);

    if (memcmp(buf, "\x7f""ELF", 4) != 0 || buf[4] != 2 || buf[5] != 1 || rd16(buf, 18) != 183) {
        free(buf);
        fprintf(stderr, "ERROR: not an AArch64 ELF64 binary\n");
        return 2;
    }

    uint64_t e_phoff = rd64(buf, 32);
    uint16_t e_phentsize = rd16(buf, 54);
    uint16_t e_phnum = rd16(buf, 56);
    if (e_phnum > 64 || e_phoff + (uint64_t)e_phnum * e_phentsize > len) {
        free(buf);
        fprintf(stderr, "ERROR: invalid ELF program headers\n");
        return 2;
    }

    PtLoad segs[64];
    int nsegs = 0;
    for (int i = 0; i < e_phnum; i++) {
        size_t o = (size_t)(e_phoff + (uint64_t)i * e_phentsize);
        if (rd32(buf, o) == 1) { /* PT_LOAD */
            segs[nsegs].flags = rd32(buf, o + 4);
            segs[nsegs].off = rd64(buf, o + 8);
            segs[nsegs].va = rd64(buf, o + 16);
            segs[nsegs].filesz = rd64(buf, o + 32);
            nsegs++;
        }
    }

    size_t off_start_str = 0, off_already_str = 0, off_port0_str = 0, off_setflags_str = 0;
    if (!find_str(buf, len, "Starting tethering services", &off_start_str) ||
        !find_str(buf, len, "Tethering already started", &off_already_str) ||
        !find_str(buf, len, "--port=0", &off_port0_str) ||
        !find_str(buf, len, "posix_spawnattr_setflags failed (%s)", &off_setflags_str)) {
        free(buf);
        printf("STATUS=UNSUPPORTED\nREASON=missing_tether_strings\n");
        return 2;
    }

    uint64_t va_start_str = 0, va_already_str = 0, va_port0_str = 0, va_setflags_str = 0;
    if (!off_to_va(segs, nsegs, off_start_str, &va_start_str) ||
        !off_to_va(segs, nsegs, off_already_str, &va_already_str) ||
        !off_to_va(segs, nsegs, off_port0_str, &va_port0_str) ||
        !off_to_va(segs, nsegs, off_setflags_str, &va_setflags_str)) {
        free(buf);
        printf("STATUS=UNSUPPORTED\nREASON=va_map_failed\n");
        return 2;
    }

    uint64_t ref_start_va = 0, ref_already_va = 0;
    for (int s = 0; s < nsegs; s++) {
        if (!(segs[s].flags & 1)) continue;
        for (uint64_t o = segs[s].off; o + 8 <= segs[s].off + segs[s].filesz; o += 4) {
            uint64_t pc = segs[s].va + (o - segs[s].off);
            uint64_t target_va = 0;
            if (decode_adrp_add(buf, len, o, pc, &target_va)) {
                if (target_va == va_start_str && ref_start_va == 0) ref_start_va = pc;
                if (target_va == va_already_str && ref_already_va == 0) ref_already_va = pc;
            }
        }
    }

    if (!ref_start_va || !ref_already_va) {
        free(buf);
        printf("STATUS=UNSUPPORTED\nREASON=ref_not_found\n");
        return 2;
    }

    /* Find function start before ref_already_va */
    uint64_t func_start_va = 0;
    uint64_t ref_already_off = 0;
    va_to_off(segs, nsegs, ref_already_va, &ref_already_off);
    for (uint64_t o = ref_already_off; o >= 4 && ref_already_off - o <= 0x300; o -= 4) {
        if (rd32(buf, o) == 0xd503233fu) { /* PACIASP */
            off_to_va(segs, nsegs, o, &func_start_va);
            break;
        }
    }
    if (!func_start_va) {
        for (uint64_t o = ref_already_off; o >= 4 && ref_already_off - o <= 0x300; o -= 4) {
            uint32_t w = rd32(buf, o);
            if (w == 0xd65f03c0u || w == 0xd65f0fffu) { /* previous RET */
                off_to_va(segs, nsegs, o + 4, &func_start_va);
                break;
            }
        }
    }
    if (!func_start_va) {
        free(buf);
        printf("STATUS=UNSUPPORTED\nREASON=func_start_not_found\n");
        return 2;
    }

    uint64_t func_start_off = 0, ref_start_off = 0;
    va_to_off(segs, nsegs, func_start_va, &func_start_off);
    va_to_off(segs, nsegs, ref_start_va, &ref_start_off);

    /* --- Patch 1: TBNZ w1, #0, target near func_start .. ref_already --- */
    uint64_t p1_off = 0;
    uint32_t p1_new = 0;
    int p1_state = 0; /* 0=not found, 1=needs patch, 2=already patched */
    for (uint64_t o = func_start_off; o < ref_already_off; o += 4) {
        uint64_t pc = func_start_va + (o - func_start_off);
        uint32_t w = rd32(buf, o);
        int is_tbnz = 0;
        uint32_t reg = 0, bit = 0;
        uint64_t target = 0;
        if (decode_tbz_tbnz(w, pc, &is_tbnz, &reg, &bit, &target) && is_tbnz && reg == 1 && bit == 0 &&
            target > pc && target < ref_already_va) {
            p1_off = o;
            p1_new = encode_b(pc, target);
            p1_state = 1;
            break;
        }
        if (decode_b(w, pc, &target) && target > pc && target < ref_already_va) {
            /* Check if next instruction is CBNZ r20 (standard signature of patched slot) */
            if (o + 4 < ref_already_off && (rd32(buf, o + 4) & 0x7F000000u) == 0x35000000u) {
                p1_off = o;
                p1_state = 2;
                break;
            }
        }
    }

    /* --- Patch 2: --port=0 guard(s) --- */
    uint64_t scan_end_off = func_start_off + 0x1600;
    if (scan_end_off > len - 8) scan_end_off = len - 8;

    uint64_t port0_first_va = 0, port0_last_va = 0;
    for (uint64_t o = func_start_off; o < scan_end_off; o += 4) {
        uint64_t pc = func_start_va + (o - func_start_off);
        uint64_t target_va = 0;
        if (decode_adrp_add(buf, len, o, pc, &target_va) && target_va == va_port0_str) {
            if (!port0_first_va) port0_first_va = pc;
            port0_last_va = pc;
        }
    }

    uint64_t p2a_off = 0, p2b_off = 0;
    uint32_t p2a_new = 0, p2b_new = 0;
    int p2_state = 0; /* 1=needs patch, 2=already patched */

    if (port0_first_va && port0_last_va) {
        uint64_t port0_first_off = 0, port0_last_off = 0;
        va_to_off(segs, nsegs, port0_first_va, &port0_first_off);
        va_to_off(segs, nsegs, port0_last_va, &port0_last_off);

        /* Find where the --port=0 block ends (look for TBZ/TBNZ/B after port0_last_off, or B before it) */
        uint64_t after_port0_va = 0;
        uint32_t guard_reg = 0;
        uint64_t guard_pc = port0_first_va - 4;
        uint32_t guard_w = rd32(buf, port0_first_off - 4);
        int is_tbnz = 0;
        uint32_t bit = 0;
        uint64_t b_target = 0;

        if (decode_tbz_tbnz(guard_w, guard_pc, &is_tbnz, &guard_reg, &bit, &b_target) &&
            is_tbnz && bit == 0 && b_target > port0_last_va) {
            p2b_off = port0_first_off - 4;
            p2b_new = encode_b(guard_pc, b_target);
            after_port0_va = b_target;
            p2_state = 1;

            /* Also check up to 0x180 bytes earlier for TBZ guard_reg, #0, port0_first_va */
            for (uint64_t o = (port0_first_off > 0x180 ? port0_first_off - 0x180 : func_start_off); o < port0_first_off - 4; o += 4) {
                uint64_t pc = func_start_va + (o - func_start_off);
                uint32_t w = rd32(buf, o);
                int t2 = 0;
                uint32_t r2 = 0, b2 = 0;
                uint64_t tgt2 = 0;
                if (decode_tbz_tbnz(w, pc, &t2, &r2, &b2, &tgt2) && !t2 && r2 == guard_reg && b2 == 0 && tgt2 == port0_first_va) {
                    p2a_off = o;
                    p2a_new = encode_b(pc, after_port0_va);
                    break;
                }
            }
        } else if (decode_b(guard_w, guard_pc, &b_target) && b_target > port0_last_va) {
            p2b_off = port0_first_off - 4;
            p2_state = 2;
            /* Check if an earlier B also jumps to b_target */
            for (uint64_t o = (port0_first_off > 0x180 ? port0_first_off - 0x180 : func_start_off); o < port0_first_off - 4; o += 4) {
                uint64_t pc = func_start_va + (o - func_start_off);
                uint64_t tgt2 = 0;
                if (decode_b(rd32(buf, o), pc, &tgt2) && tgt2 == b_target) {
                    p2a_off = o;
                    break;
                }
            }
        }
    }

    /* --- Patch 3: POSIX_SPAWN_CLOEXEC_DEFAULT (0x100) before posix_spawnattr_setflags --- */
    uint64_t setflags_ref_va = 0;
    for (uint64_t o = func_start_off; o < scan_end_off; o += 4) {
        uint64_t pc = func_start_va + (o - func_start_off);
        uint64_t target_va = 0;
        if (decode_adrp_add(buf, len, o, pc, &target_va) && target_va == va_setflags_str) {
            setflags_ref_va = pc;
            break;
        }
    }

    uint64_t p3_off = 0;
    uint32_t p3_new = 0;
    int p3_state = 0; /* 1=needs patch, 2=already patched */
    if (setflags_ref_va) {
        uint64_t setflags_ref_off = 0;
        va_to_off(segs, nsegs, setflags_ref_va, &setflags_ref_off);
        uint64_t start_search = (setflags_ref_off > 0x60) ? (setflags_ref_off - 0x60) : func_start_off;
        for (uint64_t o = setflags_ref_off; o >= start_search; o -= 4) {
            uint32_t w = rd32(buf, o);
            if ((w & 0xFFE0001Fu) == 0x52800001u) { /* MOVZ w1, #imm16 */
                uint32_t imm16 = (w >> 5) & 0xFFFFu;
                if (imm16 & 0x100u) {
                    p3_off = o;
                    p3_new = 0x52800001u | ((imm16 & ~0x100u) << 5);
                    p3_state = 1;
                    break;
                } else if (imm16 == 0x40u || imm16 == 0x44u) {
                    p3_off = o;
                    p3_state = 2;
                    break;
                }
            }
        }
    }

    if (p1_state == 0 || p2_state == 0 || p3_state == 0) {
        free(buf);
        printf("STATUS=UNSUPPORTED\nP1=%d\nP2=%d\nP3=%d\n", p1_state, p2_state, p3_state);
        return 2;
    }

    int all_patched = (p1_state == 2 && p2_state == 2 && p3_state == 2);
    int all_stock = (p1_state == 1 && p2_state == 1 && p3_state == 1);

    if (!mode_patch) {
        printf("STATUS=%s\n", all_patched ? "PATCHED" : (all_stock ? "STOCK" : "PARTIAL"));
        printf("P1_OFF=0x%llx\nP1_STATE=%d\n", (unsigned long long)p1_off, p1_state);
        printf("P2A_OFF=0x%llx\nP2B_OFF=0x%llx\nP2_STATE=%d\n", (unsigned long long)p2a_off, (unsigned long long)p2b_off, p2_state);
        printf("P3_OFF=0x%llx\nP3_STATE=%d\n", (unsigned long long)p3_off, p3_state);
        free(buf);
        return 0;
    }

    if (p1_state == 1) wr32(buf, (size_t)p1_off, p1_new);
    if (p2_state == 1) {
        if (p2a_off) wr32(buf, (size_t)p2a_off, p2a_new);
        wr32(buf, (size_t)p2b_off, p2b_new);
    }
    if (p3_state == 1) wr32(buf, (size_t)p3_off, p3_new);

    FILE *out = fopen(out_path, "wb");
    if (!out || fwrite(buf, 1, len, out) != len) {
        if (out) fclose(out);
        free(buf);
        fprintf(stderr, "ERROR: write failed\n");
        return 1;
    }
    fclose(out);
    free(buf);
    printf("STATUS=%s\nP1=0x%llx\nP2A=0x%llx\nP2B=0x%llx\nP3=0x%llx\n",
           all_patched ? "ALREADY_PATCHED" : "PATCHED",
           (unsigned long long)p1_off, (unsigned long long)p2a_off, (unsigned long long)p2b_off, (unsigned long long)p3_off);
    return 0;
}
