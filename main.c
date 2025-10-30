#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <ctype.h>
#include <stdint.h>
#include <immintrin.h>
#include <stdbool.h>

#ifdef _WIN32
#include <windows.h>
#include <io.h>
#define PATH_BUF_SIZE MAX_PATH
#else
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <limits.h>
#include <time.h>
#define PATH_BUF_SIZE PATH_MAX
#endif

#define BUFFER_SIZE (256 * 1024)
#define min(a, b) ((a) < (b) ? (a) : (b))
#define FAKE_THRESHOLD 0.9f

struct WAV_HEADER {
    unsigned char riff[4];
    unsigned int overall_size;
    unsigned char wave[4];
    unsigned char fmt_chunk_marker[4];
    unsigned int length_of_fmt;
    unsigned int format_type;
    unsigned int channels;
    unsigned int sample_rate;
    unsigned int byterate;
    unsigned int block_align;
    unsigned int bits_per_sample;
    unsigned char data_chunk_header[4];
    unsigned int data_size;
};

typedef struct {
    const unsigned char *data;
    size_t pos;
    size_t size;
} MemReader;

static inline MemReader* mr_create(const unsigned char *data, size_t size) {
    MemReader *mr = malloc(sizeof(MemReader));
    mr->data = data;
    mr->pos = 0;
    mr->size = size;
    return mr;
}

static inline void mr_destroy(MemReader *mr) {
    free(mr);
}

static inline int mr_getc(MemReader *mr) {
    if (mr->pos >= mr->size) return EOF;
    return mr->data[mr->pos++];
}

static inline void mr_skip(MemReader *mr, size_t n) {
    mr->pos += n;
    if (mr->pos > mr->size) mr->pos = mr->size;
}

static inline size_t mr_read(MemReader *mr, void *dest, size_t n) {
    size_t to_copy = (n > mr->size - mr->pos) ? mr->size - mr->pos : n;
    if (to_copy) memcpy(dest, mr->data + mr->pos, to_copy);
    mr->pos += to_copy;
    return to_copy;
}

static inline uint32_t read32le_inline(const unsigned char *b) {
    return b[0] | (b[1] << 8) | (b[2] << 16) | (b[3] << 24);
}

static inline uint16_t read16le_inline(const unsigned char *b) {
    return b[0] | (b[1] << 8);
}

static inline uint64_t read64le_inline(const unsigned char *b) {
    return (uint64_t)b[0] | ((uint64_t)b[1] << 8) | ((uint64_t)b[2] << 16) | ((uint64_t)b[3] << 24) |
           ((uint64_t)b[4] << 32) | ((uint64_t)b[5] << 40) | ((uint64_t)b[6] << 48) | ((uint64_t)b[7] << 56);
}

static inline uint32_t read32be_inline(const unsigned char *b) {
    return (b[0] << 24) | (b[1] << 16) | (b[2] << 8) | b[3];
}

static inline uint16_t read16be_inline(const unsigned char *b) {
    return (b[0] << 8) | b[1];
}

static inline uint64_t read64be_inline(const unsigned char *b) {
    return ((uint64_t)b[0] << 56) | ((uint64_t)b[1] << 48) | ((uint64_t)b[2] << 40) | ((uint64_t)b[3] << 32) |
           ((uint64_t)b[4] << 24) | ((uint64_t)b[5] << 16) | ((uint64_t)b[6] << 8) | b[7];
}

static inline double read_double_be(const unsigned char *b) {
    union { double d; uint64_t u; } conv;
    conv.u = read64be_inline(b);
    return conv.d;
}

static inline int read_var_len(MemReader *mr) {
    int len = 0;
    int byte;
    do {
        byte = mr_getc(mr);
        if (byte == EOF) return 0;
        len = (len << 7) | (byte & 0x7F);
    } while (byte & 0x80);
    return len;
}

static const unsigned char asf_header_guid[16] = {0x30, 0x26, 0xB2, 0x75, 0x8E, 0x66, 0xCF, 0x11, 0xA6, 0xD9, 0x00, 0xAA, 0x00, 0x62, 0xCE, 0x6C};

static const int mp3_frame_size_base[2][16][4][2] = {
    {
        {{0, 0}, {0, 0}, {0, 0}, {0, 0}},
        {{104, 105}, {96, 97}, {144, 145}, {0, 0}},
        {{130, 131}, {120, 121}, {180, 181}, {0, 0}},
        {{156, 157}, {144, 145}, {216, 217}, {0, 0}},
        {{182, 183}, {168, 169}, {252, 253}, {0, 0}},
        {{208, 209}, {192, 193}, {288, 289}, {0, 0}},
        {{261, 262}, {240, 241}, {360, 361}, {0, 0}},
        {{313, 314}, {288, 289}, {432, 433}, {0, 0}},
        {{365, 366}, {336, 337}, {504, 505}, {0, 0}},
        {{417, 418}, {384, 385}, {576, 577}, {0, 0}},
        {{522, 523}, {480, 481}, {720, 721}, {0, 0}},
        {{626, 627}, {576, 577}, {864, 865}, {0, 0}},
        {{731, 732}, {672, 673}, {1008, 1009}, {0, 0}},
        {{835, 836}, {768, 769}, {1152, 1153}, {0, 0}},
        {{1044, 1045}, {960, 961}, {1440, 1441}, {0, 0}},
        {{0, 0}, {0, 0}, {0, 0}, {0, 0}},
    },
    {
        {{0, 0}, {0, 0}, {0, 0}, {0, 0}},
        {{52, 53}, {48, 49}, {72, 73}, {0, 0}},
        {{65, 66}, {60, 61}, {90, 91}, {0, 0}},
        {{78, 79}, {72, 73}, {108, 109}, {0, 0}},
        {{91, 92}, {84, 85}, {126, 127}, {0, 0}},
        {{104, 105}, {96, 97}, {144, 145}, {0, 0}},
        {{130, 131}, {120, 121}, {180, 181}, {0, 0}},
        {{156, 157}, {144, 145}, {216, 217}, {0, 0}},
        {{182, 183}, {168, 169}, {252, 253}, {0, 0}},
        {{208, 209}, {192, 193}, {288, 289}, {0, 0}},
        {{261, 262}, {240, 241}, {360, 361}, {0, 0}},
        {{313, 314}, {288, 289}, {432, 433}, {0, 0}},
        {{365, 366}, {336, 337}, {504, 505}, {0, 0}},
        {{417, 418}, {384, 385}, {576, 577}, {0, 0}},
        {{522, 523}, {480, 481}, {720, 721}, {0, 0}},
        {{0, 0}, {0, 0}, {0, 0}, {0, 0}},
    },
};

static const unsigned char* find_next_mp3_sync(const unsigned char* p, const unsigned char* end) {
#if defined(__AVX512F__)
    while (p < end - 64) {
        // Align to 64-byte boundary
        while (p < end - 64 && ((uintptr_t)p % 64 != 0)) {
            if (*p == 0xFF && (p + 1 < end) && (p[1] & 0xE0) == 0xE0) {
                return p;
            }
            p++;
        }
        if (p >= end - 64) break;

        __m512i bytes = _mm512_load_si512((const __m512i*)p); // Assuming aligned after pre-loop
        __m512i ff = _mm512_set1_epi8(0xFF);
        __m512i cmp = _mm512_cmpeq_epi8(bytes, ff);
        uint64_t mask = _mm512_movemask_epi8(cmp);
        while (mask) {
            int bit = __builtin_ctzll(mask);
            const unsigned char* cand = p + bit;
            if (cand + 1 < end && (cand[1] & 0xE0) == 0xE0) {
                return cand;
            }
            mask &= mask - 1;
        }
        p += 64;
    }
#endif
#if defined(__AVX2__)
    while (p < end - 32) {
        // Align to 32-byte boundary
        while (p < end - 32 && ((uintptr_t)p % 32 != 0)) {
            if (*p == 0xFF && (p + 1 < end) && (p[1] & 0xE0) == 0xE0) {
                return p;
            }
            p++;
        }
        if (p >= end - 32) break;

        __m256i bytes = _mm256_load_si256((const __m256i*)p); // Aligned load
        __m256i ff = _mm256_set1_epi8(0xFF);
        __m256i cmp = _mm256_cmpeq_epi8(bytes, ff);
        uint32_t mask = _mm256_movemask_epi8(cmp);
        while (mask) {
            int bit = __builtin_ctz(mask);
            const unsigned char* cand = p + bit;
            if (cand + 1 < end && (cand[1] & 0xE0) == 0xE0) {
                return cand;
            }
            mask &= mask - 1;
        }
        p += 32;
    }
#endif
#if defined(__SSE2__)
    while (p < end - 16) {
        __m128i bytes = _mm_loadu_si128((const __m128i*)p);
        __m128i ff = _mm_set1_epi8(0xFF);
        __m128i cmp = _mm_cmpeq_epi8(bytes, ff);
        int mask = _mm_movemask_epi8(cmp);
        while (mask) {
            int bit = __builtin_ctz(mask);
            const unsigned char* cand = p + bit;
            if (cand + 1 < end && (cand[1] & 0xE0) == 0xE0) {
                return cand;
            }
            mask &= mask - 1;
        }
        p += 16;
    }
#endif
    for (; p < end - 1; p++) {
        if (*p == 0xFF && (p[1] & 0xE0) == 0xE0) {
            return p;
        }
    }
    return NULL;
}

static const unsigned char* find_next_aac_sync(const unsigned char* p, const unsigned char* end) {
#if defined(__AVX512F__)
    while (p < end - 64) {
        while (p < end - 64 && ((uintptr_t)p % 64 != 0)) {
            if (*p == 0xFF && (p + 1 < end) && (p[1] & 0xF0) == 0xF0) {
                return p;
            }
            p++;
        }
        if (p >= end - 64) break;

        __m512i bytes = _mm512_load_si512((const __m512i*)p);
        __m512i ff = _mm512_set1_epi8(0xFF);
        __m512i cmp = _mm512_cmpeq_epi8(bytes, ff);
        uint64_t mask = _mm512_movemask_epi8(cmp);
        while (mask) {
            int bit = __builtin_ctzll(mask);
            const unsigned char* cand = p + bit;
            if (cand + 1 < end && (cand[1] & 0xF0) == 0xF0) {
                return cand;
            }
            mask &= mask - 1;
        }
        p += 64;
    }
#endif
#if defined(__AVX2__)
    while (p < end - 32) {
        while (p < end - 32 && ((uintptr_t)p % 32 != 0)) {
            if (*p == 0xFF && (p + 1 < end) && (p[1] & 0xF0) == 0xF0) {
                return p;
            }
            p++;
        }
        if (p >= end - 32) break;

        __m256i bytes = _mm256_load_si256((const __m256i*)p);
        __m256i ff = _mm256_set1_epi8(0xFF);
        __m256i cmp = _mm256_cmpeq_epi8(bytes, ff);
        uint32_t mask = _mm256_movemask_epi8(cmp);
        while (mask) {
            int bit = __builtin_ctz(mask);
            const unsigned char* cand = p + bit;
            if (cand + 1 < end && (cand[1] & 0xF0) == 0xF0) {
                return cand;
            }
            mask &= mask - 1;
        }
        p += 32;
    }
#endif
#if defined(__SSE2__)
    while (p < end - 16) {
        __m128i bytes = _mm_loadu_si128((const __m128i*)p);
        __m128i ff = _mm_set1_epi8(0xFF);
        __m128i cmp = _mm_cmpeq_epi8(bytes, ff);
        int mask = _mm_movemask_epi8(cmp);
        while (mask) {
            int bit = __builtin_ctz(mask);
            const unsigned char* cand = p + bit;
            if (cand + 1 < end && (cand[1] & 0xF0) == 0xF0) {
                return cand;
            }
            mask &= mask - 1;
        }
        p += 16;
    }
#endif
    for (; p < end - 1; p++) {
        if (*p == 0xFF && (p[1] & 0xF0) == 0xF0) {
            return p;
        }
    }
    return NULL;
}

static const unsigned char* find_next_ac3_sync(const unsigned char* p, const unsigned char* end) {
#if defined(__AVX512F__)
    while (p < end - 64) {
        while (p < end - 64 && ((uintptr_t)p % 64 != 0)) {
            if (*p == 0x0B && (p + 1 < end) && p[1] == 0x77) {
                return p;
            }
            p++;
        }
        if (p >= end - 64) break;

        __m512i bytes = _mm512_load_si512((const __m512i*)p);
        __m512i ob = _mm512_set1_epi8(0x0B);
        __m512i cmp = _mm512_cmpeq_epi8(bytes, ob);
        uint64_t mask = _mm512_movemask_epi8(cmp);
        while (mask) {
            int bit = __builtin_ctzll(mask);
            const unsigned char* cand = p + bit;
            if (cand + 1 < end && cand[1] == 0x77) {
                return cand;
            }
            mask &= mask - 1;
        }
        p += 64;
    }
#endif
#if defined(__AVX2__)
    while (p < end - 32) {
        while (p < end - 32 && ((uintptr_t)p % 32 != 0)) {
            if (*p == 0x0B && (p + 1 < end) && p[1] == 0x77) {
                return p;
            }
            p++;
        }
        if (p >= end - 32) break;

        __m256i bytes = _mm256_load_si256((const __m256i*)p);
        __m256i ob = _mm256_set1_epi8(0x0B);
        __m256i cmp = _mm256_cmpeq_epi8(bytes, ob);
        uint32_t mask = _mm256_movemask_epi8(cmp);
        while (mask) {
            int bit = __builtin_ctz(mask);
            const unsigned char* cand = p + bit;
            if (cand + 1 < end && cand[1] == 0x77) {
                return cand;
            }
            mask &= mask - 1;
        }
        p += 32;
    }
#endif
#if defined(__SSE2__)
    while (p < end - 16) {
        __m128i bytes = _mm_loadu_si128((const __m128i*)p);
        __m128i ob = _mm_set1_epi8(0x0B);
        __m128i cmp = _mm_cmpeq_epi8(bytes, ob);
        int mask = _mm_movemask_epi8(cmp);
        while (mask) {
            int bit = __builtin_ctz(mask);
            const unsigned char* cand = p + bit;
            if (cand + 1 < end && cand[1] == 0x77) {
                return cand;
            }
            mask &= mask - 1;
        }
        p += 16;
    }
#endif
    for (; p < end - 1; p++) {
        if (*p == 0x0B && p[1] == 0x77) {
            return p;
        }
    }
    return NULL;
}

static const unsigned char* find_next_dts_sync(const unsigned char* p, const unsigned char* end) {
#if defined(__AVX512F__)
    while (p < end - 64) {
        while (p < end - 64 && ((uintptr_t)p % 64 != 0)) {
            if (*p == 0x7F && (p + 3 < end) && p[1] == 0xFE && p[2] == 0x80 && p[3] == 0x01) {
                return p;
            }
            p++;
        }
        if (p >= end - 64) break;

        __m512i bytes = _mm512_load_si512((const __m512i*)p);
        __m512i sevenf = _mm512_set1_epi8(0x7F);
        __m512i cmp = _mm512_cmpeq_epi8(bytes, sevenf);
        uint64_t mask = _mm512_movemask_epi8(cmp);
        while (mask) {
            int bit = __builtin_ctzll(mask);
            const unsigned char* cand = p + bit;
            if (cand + 3 < end && cand[1] == 0xFE && cand[2] == 0x80 && cand[3] == 0x01) {
                return cand;
            }
            mask &= mask - 1;
        }
        p += 64;
    }
#endif
#if defined(__AVX2__)
    while (p < end - 32) {
        while (p < end - 32 && ((uintptr_t)p % 32 != 0)) {
            if (*p == 0x7F && (p + 3 < end) && p[1] == 0xFE && p[2] == 0x80 && p[3] == 0x01) {
                return p;
            }
            p++;
        }
        if (p >= end - 32) break;

        __m256i bytes = _mm256_load_si256((const __m256i*)p);
        __m256i sevenf = _mm256_set1_epi8(0x7F);
        __m256i cmp = _mm256_cmpeq_epi8(bytes, sevenf);
        uint32_t mask = _mm256_movemask_epi8(cmp);
        while (mask) {
            int bit = __builtin_ctz(mask);
            const unsigned char* cand = p + bit;
            if (cand + 3 < end && cand[1] == 0xFE && cand[2] == 0x80 && cand[3] == 0x01) {
                return cand;
            }
            mask &= mask - 1;
        }
        p += 32;
    }
#endif
#if defined(__SSE2__)
    while (p < end - 16) {
        __m128i bytes = _mm_loadu_si128((const __m128i*)p);
        __m128i sevenf = _mm_set1_epi8(0x7F);
        __m128i cmp = _mm_cmpeq_epi8(bytes, sevenf);
        int mask = _mm_movemask_epi8(cmp);
        while (mask) {
            int bit = __builtin_ctz(mask);
            const unsigned char* cand = p + bit;
            if (cand + 3 < end && cand[1] == 0xFE && cand[2] == 0x80 && cand[3] == 0x01) {
                return cand;
            }
            mask &= mask - 1;
        }
        p += 16;
    }
#endif
    for (; p < end - 3; p++) {
        if (*p == 0x7F && p[1] == 0xFE && p[2] == 0x80 && p[3] == 0x01) {
            return p;
        }
    }
    return NULL;
}

static const unsigned char* find_next_truehd_sync(const unsigned char* p, const unsigned char* end) {
#if defined(__AVX512F__)
    while (p < end - 64) {
        while (p < end - 64 && ((uintptr_t)p % 64 != 0)) {
            if (*p == 0xF8 && (p + 3 < end) && p[1] == 0x72 && p[2] == 0x6F && p[3] == 0xBA) {
                return p;
            }
            p++;
        }
        if (p >= end - 64) break;

        __m512i bytes = _mm512_load_si512((const __m512i*)p);
        __m512i f8 = _mm512_set1_epi8(0xF8);
        __m512i cmp = _mm512_cmpeq_epi8(bytes, f8);
        uint64_t mask = _mm512_movemask_epi8(cmp);
        while (mask) {
            int bit = __builtin_ctzll(mask);
            const unsigned char* cand = p + bit;
            if (cand + 3 < end && cand[1] == 0x72 && cand[2] == 0x6F && cand[3] == 0xBA) {
                return cand;
            }
            mask &= mask - 1;
        }
        p += 64;
    }
#endif
#if defined(__AVX2__)
    while (p < end - 32) {
        while (p < end - 32 && ((uintptr_t)p % 32 != 0)) {
            if (*p == 0xF8 && (p + 3 < end) && p[1] == 0x72 && p[2] == 0x6F && p[3] == 0xBA) {
                return p;
            }
            p++;
        }
        if (p >= end - 32) break;

        __m256i bytes = _mm256_load_si256((const __m256i*)p);
        __m256i f8 = _mm256_set1_epi8(0xF8);
        __m256i cmp = _mm256_cmpeq_epi8(bytes, f8);
        uint32_t mask = _mm256_movemask_epi8(cmp);
        while (mask) {
            int bit = __builtin_ctz(mask);
            const unsigned char* cand = p + bit;
            if (cand + 3 < end && cand[1] == 0x72 && cand[2] == 0x6F && cand[3] == 0xBA) {
                return cand;
            }
            mask &= mask - 1;
        }
        p += 32;
    }
#endif
#if defined(__SSE2__)
    while (p < end - 16) {
        __m128i bytes = _mm_loadu_si128((const __m128i*)p);
        __m128i f8 = _mm_set1_epi8(0xF8);
        __m128i cmp = _mm_cmpeq_epi8(bytes, f8);
        int mask = _mm_movemask_epi8(cmp);
        while (mask) {
            int bit = __builtin_ctz(mask);
            const unsigned char* cand = p + bit;
            if (cand + 3 < end && cand[1] == 0x72 && cand[2] == 0x6F && cand[3] == 0xBA) {
                return cand;
            }
            mask &= mask - 1;
        }
        p += 16;
    }
#endif
    for (; p < end - 3; p++) {
        if (*p == 0xF8 && p[1] == 0x72 && p[2] == 0x6F && p[3] == 0xBA) {
            return p;
        }
    }
    return NULL;
}

static size_t get_id3v2_size(const unsigned char *data, size_t size) {
    if (size < 10 || memcmp(data, "ID3", 3) != 0) return 0;
    int major = data[3];
    if (major == 0xFF) return 0;
    int flags = data[5];
    size_t s = ((data[6] & 0x7F) << 21) | ((data[7] & 0x7F) << 14) | ((data[8] & 0x7F) << 7) | (data[9] & 0x7F);
    if (flags & 0x10) s += 10; // footer
    s += 10;
    if (s > size) s = size;
    return s;
}

static size_t get_id3v1_size(const unsigned char *data, size_t size) {
    if (size < 128) return 0;
    const unsigned char *tail = data + size - 128;
    if (memcmp(tail, "TAG", 3) == 0) return 128;
    return 0;
}

static size_t get_apev2_size(const unsigned char *data, size_t size) {
    if (size < 32) return 0;
    const unsigned char *tail = data + size - 32;
    if (memcmp(tail, "APETAGEX", 8) == 0) {
        uint32_t ver = read32le_inline(tail + 8);
        if (ver != 1000 && ver != 2000) return 0;
        return read32le_inline(tail + 12) + 32;
    }
    return 0;
}

static int process_mp3(const unsigned char *data, size_t size, float *alleged, float *actual, bool fast_mode, bool approximate_cbr) {
    size_t id3v2_size = get_id3v2_size(data, size);
    size_t id3v1_size = get_id3v1_size(data, size);
    size_t apev2_size = 0;
    if (id3v1_size == 0) apev2_size = get_apev2_size(data, size);
    size_t tag_end = id3v1_size > apev2_size ? id3v1_size : apev2_size;
    unsigned int frame_count = 0;
    static const int bitrate_table[16] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0};
    static const int samplerate_table[4] = {44100, 48000, 32000, 0};
    int first_samplerate = 0, first_channel_mode = 0;
    float sum_bitrate = 0.0f;
    float claimed_bitrate = 0.0f;
    int samples_per_frame = 0;
    int has_vbr = 0;
    int prev_bitrate = -1;
    bool is_cbr = true;

    if (size < 10) return -1;
    const unsigned char *h = data;

    if (size >= 128) {
        const unsigned char *tail = data + size - 128;
        if (tail[0] == 'T' && tail[1] == 'A' && tail[2] == 'G') {
            id3v1_size = 128;
        }
    }

    const unsigned char *p = data + id3v2_size;
    const unsigned char *end = data + size - tag_end;

    int mpeg_version = 0;
    int channel_mode = 0;

    while (p < end - 3) {
        _mm_prefetch((const char*)p + 512, _MM_HINT_T0);

        const unsigned char *sync;
        if (p[0] == 0xFF && (p[1] & 0xE0) == 0xE0) {
            sync = p;
        } else {
            sync = find_next_mp3_sync(p, end);
            if (sync == NULL) break;
        }
        p = sync;

        int byte = p[1];
        mpeg_version = (byte >> 3) & 0x03;
        if (mpeg_version == 0x01) {
            p += 1;
            continue;
        }
        int layer = (byte >> 1) & 0x03;
        if (layer != 0x01) {
            p += 1;
            continue;
        }
        p += 2;
        if (p >= end) break;
        int bitrate_idx = (p[0] >> 4) & 0x0F;
        int samplerate_idx = (p[0] >> 2) & 0x03;
        int padding = (p[0] >> 1) & 0x01;
        p += 1;
        if (p >= end) break;
        channel_mode = (p[0] >> 6) & 0x03;
        p += 1;

        if (bitrate_idx == 0 || bitrate_idx == 15 || samplerate_idx == 3) {
            p = sync + 1;
            continue;
        }
        int bitrate = bitrate_table[bitrate_idx];
        int samplerate = samplerate_table[samplerate_idx];
        if (bitrate <= 0 || samplerate <= 0) {
            p = sync + 1;
            continue;
        }

        if (prev_bitrate == -1) {
            prev_bitrate = bitrate;
        } else if (bitrate != prev_bitrate) {
            is_cbr = false;
        }

        int idx_v = (mpeg_version == 0x03) ? 0 : 1;
        int frame_size = mp3_frame_size_base[idx_v][bitrate_idx][samplerate_idx][padding];

        const unsigned char *next_p = p + frame_size - 4;
        if (next_p >= end - 1 || next_p[0] != 0xFF || (next_p[1] & 0xE0) != 0xE0) {
            p = sync + 1;
            continue;
        }

        if (frame_count == 0) {
            first_samplerate = samplerate;
            first_channel_mode = channel_mode;
            samples_per_frame = (mpeg_version == 0x03) ? 1152 : 576;

            int xing_offset = (mpeg_version == 0x03) ? ((channel_mode == 0x03) ? 17 : 32) : ((channel_mode == 0x03) ? 9 : 17);
            p += xing_offset - 4;
            if (p + 26 > end) {
                return -1;
            }
            const unsigned char *vbr_p = p;
            if (memcmp(vbr_p, "Xing", 4) == 0 || memcmp(vbr_p, "Info", 4) == 0) {
                uint32_t flags = read32be_inline(vbr_p + 4);
                int offset = 8;
                if (flags & 0x1) {
                    uint32_t frames = read32be_inline(vbr_p + offset);
                    offset += 4;
                    if (flags & 0x2) {
                        uint32_t bytes = read32be_inline(vbr_p + offset);
                        if (frames > 0 && bytes > 0 && first_samplerate > 0) {
                            float duration = (float)frames * samples_per_frame / first_samplerate;
                            claimed_bitrate = (bytes * 8.0f) / duration / 1000.0f;
                            has_vbr = 1;
                            frame_count = frames;
                            p = end;
                        }
                    }
                }
                p = vbr_p + 26;
            } else {
                p = vbr_p + 36 - xing_offset;
                if (p + 26 > end) {
                    return -1;
                }
                const unsigned char *vbri_p = p;
                if (memcmp(vbri_p, "VBRI", 4) == 0) {
                    int offset = 4;
                    int version = read16be_inline(vbri_p + offset); offset += 2;
                    if (version == 1) {
                        offset += 2; // delay
                        offset += 2; // quality
                        uint32_t bytes = read32be_inline(vbri_p + offset); offset += 4;
                        uint32_t frames = read32be_inline(vbri_p + offset); offset += 4;
                        if (frames > 0 && bytes > 0 && first_samplerate > 0) {
                            float duration = (float)frames * samples_per_frame / first_samplerate;
                            claimed_bitrate = (bytes * 8.0f) / duration / 1000.0f;
                            has_vbr = 1;
                            frame_count = frames;
                            p = end;
                        }
                    }
                }
                p = vbri_p + 26;
            }
            sum_bitrate += bitrate;
            frame_count++;
            if (approximate_cbr && !has_vbr) {
                float bitrate_f = (float)bitrate;
                size_t data_size = size - id3v2_size - tag_end;
                float est_duration = (float)data_size * 8.0f / (bitrate_f * 1000.0f);
                frame_count = (unsigned int)(est_duration * (float)first_samplerate / (float)samples_per_frame + 0.5f);
                sum_bitrate = bitrate_f * (float)frame_count;
                p = end;
                continue;
            }
            continue;
        }

        if (samplerate != first_samplerate || channel_mode != first_channel_mode) {
            return -1;
        }

        sum_bitrate += bitrate;
        frame_count++;

        if (fast_mode && !has_vbr && frame_count >= 10 && is_cbr) {
            size_t parsed_bytes = p - (data + id3v2_size);
            float avg_frame_size = (float)parsed_bytes / (float)frame_count;
            size_t data_size = size - id3v2_size - tag_end;
            frame_count = (unsigned int)((float)data_size / avg_frame_size + 0.5f);
            sum_bitrate = (float)prev_bitrate * (float)frame_count;
            p = end;
        }

        p = next_p;
    }

    size_t data_size = size - id3v2_size - tag_end;
    if (frame_count > 0 && first_samplerate > 0) {
        float duration = (float)frame_count * samples_per_frame / first_samplerate;
        *actual = (data_size * 8.0f) / duration / 1000.0f;
        if (has_vbr) {
            *alleged = claimed_bitrate;
        } else {
            *alleged = sum_bitrate / frame_count;
        }
    } else {
        return -1;
    }
    return 0;
}

static int process_wav(const unsigned char *data, size_t size, float *alleged, float *actual) {
    MemReader *mr = mr_create(data, size);
    unsigned char buf[12];
    if (mr_read(mr, buf, 12) != 12) {
        mr_destroy(mr);
        return -1;
    }
    if (memcmp(buf, "RIFF", 4) != 0 || memcmp(buf + 8, "WAVE", 4) != 0) {
        mr_destroy(mr);
        return -1;
    }
    uint32_t riff_size = read32le_inline(buf + 4);
    size_t pos = 12;
    uint16_t format_type = 0;
    uint16_t channels = 0;
    uint32_t sample_rate = 0;
    uint32_t byterate = 0;
    uint16_t block_align = 0;
    uint16_t bits_per_sample = 0;
    uint32_t data_size = 0;
    while (pos < riff_size + 8 && pos < size) {
        unsigned char chunk[8];
        if (mr_read(mr, chunk, 8) != 8) break;
        pos += 8;
        uint32_t csize = read32le_inline(chunk + 4);
        if (memcmp(chunk, "fmt ", 4) == 0) {
            if (csize < 16) {
                mr_skip(mr, csize);
                pos += csize;
                continue;
            }
            unsigned char fmtbuf[16];
            mr_read(mr, fmtbuf, 16);
            format_type = read16le_inline(fmtbuf);
            channels = read16le_inline(fmtbuf + 2);
            sample_rate = read32le_inline(fmtbuf + 4);
            byterate = read32le_inline(fmtbuf + 8);
            block_align = read16le_inline(fmtbuf + 12);
            bits_per_sample = read16le_inline(fmtbuf + 14);
            if (csize > 16) mr_skip(mr, csize - 16);
            pos += csize;
        } else if (memcmp(chunk, "data", 4) == 0) {
            data_size = csize;
            mr_skip(mr, csize);
            pos += csize;
        } else {
            mr_skip(mr, csize);
            pos += csize;
        }
        if (csize % 2 == 1) {
            mr_skip(mr, 1);
            pos += 1;
        }
    }
    if ((format_type != 1 && format_type != 3) || data_size == 0 || sample_rate == 0 || channels == 0 || bits_per_sample == 0 || byterate == 0 || block_align == 0) {
        mr_destroy(mr);
        return -1;
    }
    if (block_align != channels * (bits_per_sample / 8) || byterate != sample_rate * block_align) {
        mr_destroy(mr);
        return -1;
    }
    float duration = (float)data_size / byterate;
    *actual = (data_size * 8.0f) / duration / 1000.0f;
    *alleged = (float)byterate * 8.0f / 1000.0f;
    mr_destroy(mr);
    return 0;
}

static int process_flac(const unsigned char *data, size_t size, float *alleged, float *actual) {
    MemReader *mr = mr_create(data, size);
    unsigned char buf[38];
    if (mr_read(mr, buf, 4) != 4) {
        mr_destroy(mr);
        return -1;
    }
    if (memcmp(buf, "fLaC", 4) != 0) {
        mr_destroy(mr);
        return -1;
    }

    size_t metadata_size = 4;
    int samplerate = 0, channels = 0, bits = 0;
    uint64_t total_samples = 0;
    int last = 0;

    while (!last && mr->pos < size) {
        mr_read(mr, buf, 4);
        last = (buf[0] & 0x80) >> 7;
        int type = buf[0] & 0x7F;
        int length = (buf[1] << 16) | (buf[2] << 8) | buf[3];
        metadata_size += 4 + length;

        if (type == 0) {
            mr_read(mr, buf, 34);
            samplerate = (buf[10] << 12) | (buf[11] << 4) | (buf[12] >> 4);
            channels = ((buf[12] >> 1) & 0x07) + 1;
            bits = ((buf[12] << 4) & 0x10 | (buf[13] >> 4)) + 1;
            total_samples = ((uint64_t)(buf[13] & 0x0F) << 32) | ((uint64_t)buf[14] << 24) |
                            (buf[15] << 16) | (buf[16] << 8) | buf[17];
            length -= 34;
        }
        if (length > 0) mr_skip(mr, length);
    }

    if (samplerate <= 0 || total_samples == 0 || channels <= 0 || bits <= 0) {
        mr_destroy(mr);
        return -1;
    }

    float duration = (float)total_samples / samplerate;
    size_t data_size = size - metadata_size;
    *actual = (data_size * 8.0f) / duration / 1000.0f;
    *alleged = (float)samplerate * channels * bits / 1000.0f;
    mr_destroy(mr);
    return 0;
}

static int process_opus(const unsigned char *data, size_t size, float *alleged, float *actual) {
    int64_t granule = 0;
    size_t read_size = (size > 65536) ? 65536 : size;
    const unsigned char *buf = data + size - read_size;
    for (int i = read_size - 4; i >= 0; i--) {
        if (memcmp(buf + i, "OggS", 4) == 0 && (buf[i + 5] & 0x04)) {
            granule = read64le_inline(buf + i + 6);
            break;
        }
    }

    if (granule <= 0) return -1;

    float duration = (float)granule / 48000.0f;
    *actual = (size * 8.0f) / duration / 1000.0f;

    MemReader *mr = mr_create(data, size);
    mr->pos = 28;
    unsigned char h[19];
    if (mr_read(mr, h, 19) != 19) {
        mr_destroy(mr);
        return -1;
    }
    if (memcmp(h, "OpusHead", 8) != 0 || h[8] != 1) {
        mr_destroy(mr);
        return -1;
    }

    int channels = h[9];
    uint32_t input_rate = read32le_inline(h + 12);
    if (channels <= 0 || input_rate <= 0) {
        mr_destroy(mr);
        return -1;
    }
    *alleged = (float)input_rate * channels * 16 / 1000.0f;
    mr_destroy(mr);
    return 0;
}

static int process_aac(const unsigned char *data, size_t size, float *alleged, float *actual) {
    size_t tag_start = get_id3v2_size(data, size);
    size_t tag_end = get_apev2_size(data, size);
    size_t data_size = size - tag_start - tag_end;
    MemReader *mr = mr_create(data, size);
    static const int samplerate_table[13] = {96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350};
    int first_samplerate = 0;
    float sum_bitrate = 0.0f;
    unsigned int num_frames = 0;

    const unsigned char *p = data + tag_start;
    const unsigned char *end = data + size - tag_end;

    while (p < end) {
        const unsigned char *sync;
        if (p[0] == 0xFF && (p + 1 < end) && (p[1] & 0xF0) == 0xF0) {
            sync = p;
        } else {
            sync = find_next_aac_sync(p, end);
            if (sync == NULL) break;
        }
        p = sync;

        int byte = p[1];
        int layer = (byte & 0x06) >> 1;
        if (layer != 0) {
            p += 1;
            continue;
        }
        int protection = byte & 0x01;

        p += 2;
        if (p + 5 > end) break;
        int samplerate_idx = (p[0] & 0x3C) >> 2;
        if (samplerate_idx > 12) {
            p = sync + 1;
            continue;
        }
        int channel_config = ((p[0] & 0x01) << 2) | ((p[1] & 0xC0) >> 6);
        int frame_length = ((p[1] & 0x03) << 11) | (p[2] << 3) | ((p[3] & 0xE0) >> 5);

        if (protection == 0) {
            p += 5;
            if (p + 2 > end) break;
            p += 2; // skip CRC
        } else {
            p += 5;
        }

        int samplerate = samplerate_table[samplerate_idx];
        if (samplerate <= 0) {
            p = sync + 1;
            continue;
        }

        if (num_frames == 0) {
            first_samplerate = samplerate;
        } else if (samplerate != first_samplerate) {
            mr_destroy(mr);
            return -1;
        }

        float frame_duration = 1024.0f / samplerate;
        float frame_bitrate = (frame_length * 8.0f) / frame_duration / 1000.0f;
        sum_bitrate += frame_bitrate;
        num_frames++;

        int header_size = protection == 0 ? 9 : 7;
        p = sync + frame_length;
    }

    mr_destroy(mr);
    if (num_frames == 0 || first_samplerate == 0) return -1;

    float duration = num_frames * 1024.0f / first_samplerate;
    *actual = (data_size * 8.0f) / duration / 1000.0f;
    *alleged = sum_bitrate / num_frames;
    return 0;
}

static int process_ac3(const unsigned char *data, size_t size, float *alleged, float *actual) {
    size_t tag_start = get_id3v2_size(data, size);
    size_t tag_end = get_apev2_size(data, size);
    size_t data_size = size - tag_start - tag_end;
    MemReader *mr = mr_create(data, size);
    static const int samplerate_tab[3] = {48000, 44100, 32000};
    static const int bitrate_tab[19] = {32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384, 448, 512, 576, 640};
    static const int frame_size_tab[38][3] = {
        {64, 69, 96}, {64, 70, 96}, {80, 87, 120}, {80, 88, 120}, {96, 104, 144},
        {96, 105, 144}, {112, 121, 168}, {112, 122, 168}, {128, 139, 192}, {128, 140, 192},
        {160, 174, 240}, {160, 175, 240}, {192, 208, 288}, {192, 209, 288}, {224, 243, 336},
        {224, 244, 336}, {256, 278, 384}, {256, 279, 384}, {320, 348, 480}, {320, 349, 480},
        {384, 417, 576}, {384, 418, 576}, {448, 487, 672}, {448, 488, 672}, {512, 557, 768},
        {512, 558, 768}, {640, 696, 960}, {640, 697, 960}, {768, 835, 1152}, {768, 836, 1152},
        {896, 975, 1344}, {896, 976, 1344}, {1024, 1114, 1536}, {1024, 1115, 1536}, {1152, 1253, 1728},
        {1152, 1254, 1728}, {1280, 1393, 1920}, {1280, 1394, 1920}
    };

    int first_samplerate = 0;
    float sum_bitrate = 0.0f;
    unsigned int num_frames = 0;

    const unsigned char *p = data + tag_start;
    const unsigned char *end = data + size - tag_end;

    while (p < end) {
        const unsigned char *sync;
        if (p[0] == 0x0B && (p + 1 < end) && p[1] == 0x77) {
            sync = p;
        } else {
            sync = find_next_ac3_sync(p, end);
            if (sync == NULL) break;
        }
        p = sync;

        p += 2;
        if (p + 4 > end) break;
        unsigned char hdr[4];
        memcpy(hdr, p, 4);
        p += 4;

        int fscod = (hdr[2] & 0xC0) >> 6;
        int frmsizecod = hdr[2] & 0x3F;

        int bsid = (hdr[3] >> 3) & 0x1F;

        if (bsid != 8) {
            p = sync + 1;
            continue;
        }

        if (fscod >= 3 || frmsizecod >= 38) {
            p = sync + 1;
            continue;
        }

        int samplerate = samplerate_tab[fscod];
        if (samplerate <= 0) {
            p = sync + 1;
            continue;
        }

        if (num_frames == 0) {
            first_samplerate = samplerate;
        } else if (samplerate != first_samplerate) {
            mr_destroy(mr);
            return -1;
        }

        int bitrate = bitrate_tab[frmsizecod >> 1];
        sum_bitrate += bitrate;
        int frame_size = frame_size_tab[frmsizecod][fscod] * 2;
        p = sync + frame_size;
        num_frames++;
    }

    mr_destroy(mr);
    if (num_frames == 0 || first_samplerate == 0) return -1;

    float duration = num_frames * 1536.0f / first_samplerate;
    *actual = (data_size * 8.0f) / duration / 1000.0f;
    *alleged = sum_bitrate / num_frames;
    return 0;
}

static int process_ogg(const unsigned char *data, size_t size, float *alleged, float *actual) {
    MemReader *mr = mr_create(data, size);
    unsigned char buf[100];
    if (mr_read(mr, buf, 100) != 100) {
        mr_destroy(mr);
        return -1;
    }
    if (memcmp(buf, "OggS", 4) != 0) {
        mr_destroy(mr);
        return -1;
    }
    int num_seg = buf[26];
    int packet_len = 0;
    for (int i = 0; i < num_seg; i++) packet_len += buf[27 + i];
    int data_pos = 27 + num_seg;
    if (data_pos + packet_len > 100) {
        mr_destroy(mr);
        return -1;
    }
    if (buf[data_pos] != 1 || memcmp(buf + data_pos + 1, "vorbis", 6) != 0) {
        mr_destroy(mr);
        return -1;
    }
    int channels = buf[data_pos + 11];
    uint32_t samplerate = read32le_inline(buf + data_pos + 12);
    int32_t bitrate_nominal = (int32_t)read32le_inline(buf + data_pos + 20);
    if (samplerate == 0 || channels <= 0) {
        mr_destroy(mr);
        return -1;
    }
    int64_t granule = 0;
    size_t read_size = (size > 65536) ? 65536 : size;
    const unsigned char *buf2 = data + size - read_size;
    for (int i = read_size - 4; i >= 0; i--) {
        if (memcmp(buf2 + i, "OggS", 4) == 0 && (buf2[i + 5] & 0x04)) {
            granule = read64le_inline(buf2 + i + 6);
            break;
        }
    }
    if (granule <= 0) {
        mr_destroy(mr);
        return -1;
    }
    float duration = (float)granule / samplerate;
    *actual = (size * 8.0f) / duration / 1000.0f;
    *alleged = bitrate_nominal > 0 ? (float)bitrate_nominal / 1000.0f : *actual;
    mr_destroy(mr);
    return 0;
}

static int process_m4a(const unsigned char *data, size_t size, float *alleged, float *actual) {
    MemReader *mr = mr_create(data, size);
    int timescale = 0;
    uint64_t mv_duration = 0;
    int is_alac = 0;
    int sample_rate = 0;
    int channels = 0;
    int bits = 16;
    float aac_bitrate = 0.0f;
    uint64_t mdat_size = 0;
    while (mr->pos < size) {
        unsigned char h[8];
        if (mr_read(mr, h, 8) != 8) break;
        uint64_t bsize = read32be_inline(h);
        char btype[5];
        memcpy(btype, h + 4, 4); btype[4] = 0;
        int hsize = 8;
        if (bsize == 1) {
            unsigned char lh[8];
            mr_read(mr, lh, 8);
            bsize = read64be_inline(lh);
            hsize = 16;
        }
        if (strcmp(btype, "mdat") == 0) {
            mdat_size = bsize - hsize;
            mr_skip(mr, bsize - hsize);
        } else if (strcmp(btype, "moov") == 0) {
            uint64_t sub_pos = 0;
            while (sub_pos < bsize - hsize) {
                unsigned char sh[8];
                mr_read(mr, sh, 8);
                sub_pos += 8;
                uint64_t ssize = read32be_inline(sh);
                char stype[5];
                memcpy(stype, sh + 4, 4); stype[4] = 0;
                int shsize = 8;
                if (ssize == 1) {
                    unsigned char lh[8];
                    mr_read(mr, lh, 8);
                    sub_pos += 8;
                    ssize = read64be_inline(lh);
                    shsize = 16;
                }
                if (strcmp(stype, "mvhd") == 0) {
                    unsigned char vh[12];
                    mr_read(mr, vh, 12);
                    sub_pos += 12;
                    int version = vh[0];
                    if (version == 0) {
                        mr_skip(mr, 8);
                        sub_pos += 8;
                        unsigned char tsc[4];
                        mr_read(mr, tsc, 4);
                        sub_pos += 4;
                        timescale = read32be_inline(tsc);
                        unsigned char d[4];
                        mr_read(mr, d, 4);
                        sub_pos += 4;
                        mv_duration = read32be_inline(d);
                    } else {
                        mr_skip(mr, 16);
                        sub_pos += 16;
                        unsigned char tsc[4];
                        mr_read(mr, tsc, 4);
                        sub_pos += 4;
                        timescale = read32be_inline(tsc);
                        unsigned char d[8];
                        mr_read(mr, d, 8);
                        sub_pos += 8;
                        mv_duration = read64be_inline(d);
                    }
                    mr_skip(mr, ssize - shsize - 12 - (version == 0 ? 20 : 36));
                    sub_pos += ssize - shsize - 12 - (version == 0 ? 20 : 36);
                } else if (strcmp(stype, "trak") == 0) {
                    uint64_t trak_pos = 0;
                    while (trak_pos < ssize - shsize) {
                        unsigned char th[8];
                        mr_read(mr, th, 8);
                        trak_pos += 8;
                        uint64_t tsize = read32be_inline(th);
                        char ttype[5];
                        memcpy(ttype, th + 4, 4); ttype[4] = 0;
                        int thsize = 8;
                        if (tsize == 1) {
                            unsigned char lh[8];
                            mr_read(mr, lh, 8);
                            trak_pos += 8;
                            tsize = read64be_inline(lh);
                            thsize = 16;
                        }
                        if (strcmp(ttype, "mdia") == 0) {
                            uint64_t md_pos = 0;
                            while (md_pos < tsize - thsize) {
                                unsigned char mh[8];
                                mr_read(mr, mh, 8);
                                md_pos += 8;
                                uint64_t msize = read32be_inline(mh);
                                char mtype[5];
                                memcpy(mtype, mh + 4, 4); mtype[4] = 0;
                                int mhsize = 8;
                                if (msize == 1) {
                                    unsigned char lh[8];
                                    mr_read(mr, lh, 8);
                                    md_pos += 8;
                                    msize = read64be_inline(lh);
                                    mhsize = 16;
                                }
                                if (strcmp(mtype, "minf") == 0) {
                                    uint64_t mi_pos = 0;
                                    while (mi_pos < msize - mhsize) {
                                        unsigned char ih[8];
                                        mr_read(mr, ih, 8);
                                        mi_pos += 8;
                                        uint64_t isize = read32be_inline(ih);
                                        char itype[5];
                                        memcpy(itype, ih + 4, 4); itype[4] = 0;
                                        int ihsize = 8;
                                        if (isize == 1) {
                                            unsigned char lh[8];
                                            mr_read(mr, lh, 8);
                                            mi_pos += 8;
                                            isize = read64be_inline(lh);
                                            ihsize = 16;
                                        }
                                        if (strcmp(itype, "stbl") == 0) {
                                            uint64_t st_pos = 0;
                                            while (st_pos < isize - ihsize) {
                                                unsigned char sh[8];
                                                mr_read(mr, sh, 8);
                                                st_pos += 8;
                                                uint64_t ssize = read32be_inline(sh);
                                                char stype[5];
                                                memcpy(stype, sh + 4, 4); stype[4] = 0;
                                                int shsize = 8;
                                                if (ssize == 1) {
                                                    unsigned char lh[8];
                                                    mr_read(mr, lh, 8);
                                                    st_pos += 8;
                                                    ssize = read64be_inline(lh);
                                                    shsize = 16;
                                                }
                                                if (strcmp(stype, "stsd") == 0) {
                                                    unsigned char sd[8];
                                                    mr_read(mr, sd, 8);
                                                    st_pos += 8;
                                                    uint32_t num_entries = read32be_inline(sd + 4);
                                                    for (uint32_t e = 0; e < num_entries; e++) {
                                                        unsigned char eh[8];
                                                        mr_read(mr, eh, 8);
                                                        st_pos += 8;
                                                        uint32_t esize = read32be_inline(eh);
                                                        char etype[5];
                                                        memcpy(etype, eh + 4, 4); etype[4] = 0;
                                                        if (strcmp(etype, "mp4a") == 0) {
                                                            is_alac = 0;
                                                        } else if (strcmp(etype, "alac") == 0) {
                                                            is_alac = 1;
                                                        } else {
                                                            mr_skip(mr, esize - 8);
                                                            st_pos += esize - 8;
                                                            continue;
                                                        }
                                                        unsigned char a[28];
                                                        mr_read(mr, a, 28);
                                                        st_pos += 28;
                                                        channels = read16be_inline(a + 16);
                                                        bits = read16be_inline(a + 18);
                                                        sample_rate = read32be_inline(a + 24) >> 16;
                                                        mr_skip(mr, 4);
                                                        st_pos += 4;
                                                        if (is_alac) {
                                                            mr_skip(mr, esize - 8 - 28 - 4);
                                                            st_pos += esize - 8 - 28 - 4;
                                                        } else {
                                                            unsigned char esh[8];
                                                            mr_read(mr, esh, 8);
                                                            st_pos += 8;
                                                            uint32_t essize = read32be_inline(esh);
                                                            char estype[5];
                                                            memcpy(estype, esh + 4, 4); estype[4] = 0;
                                                            if (strcmp(estype, "esds") == 0) {
                                                                unsigned char es[4];
                                                                mr_read(mr, es, 4);
                                                                st_pos += 4;
                                                                mr_getc(mr);
                                                                st_pos += 1;
                                                                read_var_len(mr);
                                                                mr_skip(mr, 3);
                                                                st_pos += 3;
                                                                mr_getc(mr);
                                                                st_pos += 1;
                                                                read_var_len(mr);
                                                                mr_skip(mr, 5);
                                                                st_pos += 5;
                                                                unsigned char brb[8];
                                                                mr_read(mr, brb, 8);
                                                                st_pos += 8;
                                                                uint32_t max_bitrate = read32be_inline(brb);
                                                                uint32_t avg_bitrate = read32be_inline(brb + 4);
                                                                aac_bitrate = avg_bitrate / 1000.0f;
                                                                mr_skip(mr, essize - 8 - 4 - 1 - 3 - 1 - 5 - 8); // approximate
                                                                st_pos += essize - 8 - 4 - 1 - 3 - 1 - 5 - 8;
                                                            } else {
                                                                mr_skip(mr, essize - 8);
                                                                st_pos += essize - 8;
                                                            }
                                                            mr_skip(mr, esize - 8 - 28 - 4 - essize);
                                                            st_pos += esize - 8 - 28 - 4 - essize;
                                                        }
                                                    }
                                                } else {
                                                    mr_skip(mr, ssize - shsize);
                                                    st_pos += ssize - shsize;
                                                }
                                            }
                                        } else {
                                            mr_skip(mr, isize - ihsize);
                                            mi_pos += isize - ihsize;
                                        }
                                    }
                                } else {
                                    mr_skip(mr, msize - mhsize);
                                    md_pos += msize - mhsize;
                                }
                            }
                        } else {
                            mr_skip(mr, tsize - thsize);
                            trak_pos += tsize - thsize;
                        }
                    }
                } else {
                    mr_skip(mr, ssize - shsize);
                    sub_pos += ssize - shsize;
                }
            }
        } else {
            mr_skip(mr, bsize - hsize);
        }
    }
    mr_destroy(mr);
    if (timescale == 0 || mv_duration == 0 || sample_rate == 0 || channels <= 0) return -1;
    float duration = (float)mv_duration / timescale;
    *actual = (mdat_size * 8.0f) / duration / 1000.0f;
    if (is_alac) {
        *alleged = (float)sample_rate * channels * bits / 1000.0f;
    } else {
        *alleged = aac_bitrate > 0 ? aac_bitrate : *actual;
    }
    return 0;
}

static int process_wma(const unsigned char *data, size_t size, float *alleged, float *actual) {
    MemReader *mr = mr_create(data, size);
    unsigned char buf[30];
    if (mr_read(mr, buf, 30) != 30) {
        mr_destroy(mr);
        return -1;
    }
    if (memcmp(buf, asf_header_guid, 16) != 0) {
        mr_destroy(mr);
        return -1;
    }
    uint64_t header_size = read64le_inline(buf + 16);
    uint32_t num_objs = read32le_inline(buf + 24);
    mr->pos = 30;
    int found = 0;
    float duration = 0.0f;
    uint32_t max_bitrate = 0;
    for (uint32_t i = 0; i < num_objs; i++) {
        unsigned char obj[24];
        if (mr_read(mr, obj, 24) != 24) break;
        unsigned char file_prop_guid[16] = {0xA1, 0xDC, 0xAB, 0x8C, 0x47, 0xA9, 0xCF, 0x11, 0x8E, 0xE4, 0x00, 0xC0, 0x0C, 0x20, 0x53, 0x65};
        if (memcmp(obj, file_prop_guid, 16) == 0) {
            unsigned char prop[80];
            if (mr_read(mr, prop, 80) != 80) break;
            uint64_t play_duration = read64le_inline(prop + 40);
            max_bitrate = read32le_inline(prop + 76);
            duration = play_duration / 10000000.0f;
            found = 1;
            break;
        } else {
            uint64_t obj_size = read64le_inline(obj + 16);
            mr_skip(mr, obj_size - 24);
        }
    }
    if (!found || duration <= 0 || max_bitrate == 0) {
        mr_destroy(mr);
        return -1;
    }
    *alleged = (float)max_bitrate / 1000.0f;
    *actual = (size * 8.0f) / duration / 1000.0f;
    mr_destroy(mr);
    return 0;
}

static int process_aiff(const unsigned char *data, size_t size, float *alleged, float *actual) {
    MemReader *mr = mr_create(data, size);
    unsigned char buf[12];
    if (mr_read(mr, buf, 12) != 12) {
        mr_destroy(mr);
        return -1;
    }
    if (memcmp(buf, "FORM", 4) != 0 || memcmp(buf + 8, "AIFF", 4) != 0) {
        mr_destroy(mr);
        return -1;
    }
    uint32_t form_size = read32be_inline(buf + 4);
    size_t pos = 12;
    uint16_t channels = 0;
    uint32_t num_samples = 0;
    uint16_t bits_per_sample = 0;
    float sample_rate = 0.0f;
    uint32_t data_size = 0;
    while (pos < form_size + 8 && pos < size) {
        unsigned char chunk[8];
        if (mr_read(mr, chunk, 8) != 8) break;
        pos += 8;
        uint32_t csize = read32be_inline(chunk + 4);
        if (memcmp(chunk, "COMM", 4) == 0) {
            if (csize < 18) {
                mr_skip(mr, csize);
                pos += csize;
                continue;
            }
            unsigned char commbuf[18];
            mr_read(mr, commbuf, 18);
            channels = read16be_inline(commbuf);
            num_samples = read32be_inline(commbuf + 2);
            bits_per_sample = read16be_inline(commbuf + 6);
            unsigned char ext[10];
            memcpy(ext, commbuf + 8, 10);
            int exponent = read16be_inline(ext) - 16383;
            uint64_t mantissa = ((uint64_t)read32be_inline(ext + 2) << 32) | read32be_inline(ext + 6);
            sample_rate = ldexpf((float)mantissa, exponent - 64);
            if (csize > 18) mr_skip(mr, csize - 18);
            pos += csize;
        } else if (memcmp(chunk, "SSND", 4) == 0) {
            if (csize < 8) {
                mr_skip(mr, csize);
                pos += csize;
                continue;
            }
            unsigned char ssnd[8];
            mr_read(mr, ssnd, 8);
            uint32_t offset = read32be_inline(ssnd);
            data_size = csize - 8;
            mr_skip(mr, csize - 8);
            pos += csize;
        } else {
            mr_skip(mr, csize);
            pos += csize;
        }
    }
    if (channels == 0 || sample_rate == 0.0f || num_samples == 0 || bits_per_sample == 0 || data_size == 0) {
        mr_destroy(mr);
        return -1;
    }
    float duration = (float)num_samples / sample_rate;
    *alleged = sample_rate * channels * bits_per_sample / 1000.0f;
    *actual = (data_size * 8.0f) / duration / 1000.0f;
    mr_destroy(mr);
    return 0;
}

static int process_ape(const unsigned char *data, size_t size, float *alleged, float *actual) {
    MemReader *mr = mr_create(data, size);
    unsigned char buf[76];
    if (mr_read(mr, buf, 76) != 76) {
        mr_destroy(mr);
        return -1;
    }
    if (memcmp(buf, "MAC ", 4) != 0) {
        mr_destroy(mr);
        return -1;
    }
    int desc_len = read32le_inline(buf + 8);
    if (desc_len != 52) {
        mr_destroy(mr);
        return -1;
    }
    int head_len = read32le_inline(buf + 12);
    if (head_len != 24) {
        mr_destroy(mr);
        return -1;
    }
    int offset = desc_len;
    int channels = read16le_inline(buf + offset + 16);
    int bits = read16le_inline(buf + offset + 14);
    uint32_t samplerate = read32le_inline(buf + offset + 18);
    uint32_t blocks_per_frame = read32le_inline(buf + offset + 4);
    uint32_t final_frame_blocks = read32le_inline(buf + offset + 8);
    uint32_t total_frames = read32le_inline(buf + offset + 12);
    uint64_t total_samples = (uint64_t)(total_frames - 1) * blocks_per_frame + final_frame_blocks;
    if (samplerate == 0 || total_samples == 0 || channels <= 0 || bits <= 0) {
        mr_destroy(mr);
        return -1;
    }
    float duration = (float)total_samples / samplerate;
    *alleged = (float)samplerate * channels * bits / 1000.0f;
    unsigned char tagbuf[32];
    mr->pos = size - 32;
    mr_read(mr, tagbuf, 32);
    size_t ape_size = 0;
    if (memcmp(tagbuf, "APETAGEX", 8) == 0) {
        ape_size = read32le_inline(tagbuf + 12);
    }
    *actual = ((size - ape_size) * 8.0f) / duration / 1000.0f;
    mr_destroy(mr);
    return 0;
}

static int process_raw(const unsigned char *data, size_t size, float *alleged, float *actual) {
    int channels = 2;
    int bits = 16;
    uint32_t samplerate = 44100;
    uint32_t byterate = samplerate * channels * (bits / 8);
    float duration = (float)size / byterate;
    *alleged = (float)byterate * 8 / 1000.0f;
    *actual = *alleged;
    return 0;
}

typedef struct {
    MemReader *mr;
    int current_byte;
    int bit_pos;
} BitReader;

static inline BitReader* br_create(MemReader *mr) {
    BitReader *br = malloc(sizeof(BitReader));
    br->mr = mr;
    br->current_byte = 0;
    br->bit_pos = 8;
    return br;
}

static inline void br_destroy(BitReader *br) {
    free(br);
}

static inline int br_read_bits(BitReader *br, int n) {
    int value = 0;
    int bits = 0;
    while (bits < n) {
        if (br->bit_pos == 8) {
            br->current_byte = mr_getc(br->mr);
            if (br->current_byte == EOF) return 0;
            br->bit_pos = 0;
        }
        int bits_to_read = min(n - bits, 8 - br->bit_pos);
        value <<= bits_to_read;
        value |= ( (br->current_byte >> (8 - br->bit_pos - bits_to_read)) & ((1 << bits_to_read) - 1) );
        br->bit_pos += bits_to_read;
        bits += bits_to_read;
    }
    return value;
}

static int process_eac3(const unsigned char *data, size_t size, float *alleged, float *actual) {
    size_t tag_start = get_id3v2_size(data, size);
    size_t tag_end = get_apev2_size(data, size);
    size_t data_size = size - tag_start - tag_end;
    MemReader *mr = mr_create(data, size);
    BitReader *br = br_create(mr);
    static const int samplerate_tab[4] = {48000, 44100, 32000, 0};
    static const int num_blocks_tab[4] = {1,2,3,6};

    int first_samplerate = 0;
    float sum_bitrate = 0.0f;
    float sum_samples = 0.0f;
    unsigned int num_frames = 0;

    const unsigned char *p = data + tag_start;
    const unsigned char *end = data + size - tag_end;

    while (p < end - 2) {
        const unsigned char *sync;
        if (p[0] == 0x0B && (p + 1 < end) && p[1] == 0x77) {
            sync = p;
        } else {
            sync = find_next_ac3_sync(p, end);
            if (sync == NULL) break;
        }
        p = sync;

        mr->pos = p - data + 2;
        br->bit_pos = 8; // reset bit pos

        br_read_bits(br, 16); // crc1

        int strmtyp = br_read_bits(br, 2);

        int substreamid = br_read_bits(br, 3);

        int frmsiz = br_read_bits(br, 11);

        int frame_size = (frmsiz +1) * 2;

        if (frame_size < 2 || (p + frame_size > end)) {
            p += 1;
            continue;
        }

        int fscod = br_read_bits(br, 2);

        int numblkscod;

        int samplerate;

        if (fscod == 3) {
            int fscod2 = br_read_bits(br, 2);
            samplerate = samplerate_tab[fscod2] / 2;
            numblkscod = 3;
        } else {
            numblkscod = br_read_bits(br, 2);
            samplerate = samplerate_tab[fscod];
        }

        if (samplerate == 0) {
            p += 1;
            continue;
        }

        if (first_samplerate == 0) first_samplerate = samplerate;
        else if (samplerate != first_samplerate) {
            br_destroy(br);
            mr_destroy(mr);
            return -1;
        }

        int acmod = br_read_bits(br, 3);

        int lfeon = br_read_bits(br, 1);

        // skip other fields for now

        int num_blocks = num_blocks_tab[numblkscod];

        int samples = 256 * num_blocks;

        sum_samples += samples;

        float frame_duration = (float)samples / samplerate;

        float bitrate = (float)frame_size * 8.0f / frame_duration / 1000.0f;

        sum_bitrate += bitrate;

        num_frames++;

        p = sync + frame_size;
    }

    br_destroy(br);
    mr_destroy(mr);
    if (num_frames == 0 || first_samplerate == 0) return -1;

    float duration = sum_samples / first_samplerate;
    *actual = (data_size * 8.0f) / duration / 1000.0f;
    *alleged = sum_bitrate / num_frames;
    return 0;
}

static int process_dts(const unsigned char *data, size_t size, float *alleged, float *actual) {
    size_t tag_start = get_id3v2_size(data, size);
    size_t tag_end = get_apev2_size(data, size);
    size_t data_size = size - tag_start - tag_end;
    MemReader *mr = mr_create(data, size);
    BitReader *br = br_create(mr);
    static const int samplerate_tab[16] = {0, 8000, 16000, 32000, 0, 0, 11025, 22050, 44100, 0, 0, 12000, 24000, 48000, 0, 0};
    static const int bitrate_tab[32] = {32,56,64,96,112,128,192,224,256,320,384,448,512,576,640,768,960,1024,1152,1280,1344,1408,1411,1472,1536,0,0,0,0,0,0,0}; // last open, variable, lossless set to 0

    int first_samplerate = 0;
    float sum_bitrate = 0.0f;
    float sum_samples = 0.0f;
    unsigned int num_frames = 0;
    int is_vbr = 0;

    const unsigned char *p = data + tag_start;
    const unsigned char *end = data + size - tag_end;

    while (p < end - 4) {
        const unsigned char *sync;
        if (p[0] == 0x7F && (p + 3 < end) && p[1] == 0xFE && p[2] == 0x80 && p[3] == 0x01) {
            sync = p;
        } else {
            sync = find_next_dts_sync(p, end);
            if (sync == NULL) break;
        }
        p = sync;

        mr->pos = p - data + 4;
        br->bit_pos = 8;

        int ftype = br_read_bits(br, 1);

        int short_ = br_read_bits(br, 5);

        int cpf = br_read_bits(br, 1);

        int nblks = br_read_bits(br, 7);

        int fsize = br_read_bits(br, 14) + 1;

        if (fsize < 96) {
            p += 1;
            continue;
        }

        if ((p + fsize > end)) {
            p += 1;
            continue;
        }

        int amode = br_read_bits(br, 6);

        int sfreq = br_read_bits(br, 4);

        int rate = br_read_bits(br, 5);

        int samplerate = samplerate_tab[sfreq];

        if (samplerate <= 0) {
            p += 1;
            continue;
        }

        if (first_samplerate == 0) first_samplerate = samplerate;
        else if (samplerate != first_samplerate) {
            br_destroy(br);
            mr_destroy(mr);
            return -1;
        }

        int samples = (nblks + 1) * 32;

        sum_samples += samples;

        int bitrate = bitrate_tab[rate];

        if (rate == 26) is_vbr = 1;
        else if (rate == 27) bitrate = first_samplerate * (amode +1) * 16 / 1000; // lossless, alleged PCM

        sum_bitrate += bitrate;

        num_frames++;

        p = sync + fsize;
    }

    br_destroy(br);
    mr_destroy(mr);
    if (num_frames == 0 || first_samplerate == 0) return -1;

    float duration = sum_samples / first_samplerate;
    *actual = (data_size * 8.0f) / duration / 1000.0f;
    if (is_vbr) *alleged = *actual;
    else *alleged = sum_bitrate / num_frames;
    return 0;
}

static int process_truehd(const unsigned char *data, size_t size, float *alleged, float *actual) {
    size_t tag_start = get_id3v2_size(data, size);
    size_t tag_end = get_apev2_size(data, size);
    size_t data_size = size - tag_start - tag_end;
    static const int truehd_samplerate[16] = {48000, 96000, 192000, 0, 0, 0, 0, 0, 44100, 88200, 176400, 0, 48000, 96000, 192000, 0};
    static const int truehd_channels[16] = {2, 3, 4, 5, 6, 6, 7, 8, 2, 3, 4, 5, 6, 6, 7, 8};

    int first_samplerate = 0;
    int first_channels = 0;
    float sum_samples = 0.0f;
    unsigned int num_frames = 0;

    const unsigned char *p = data + tag_start;
    const unsigned char *end = data + size - tag_end;

    while (p < end - 4) {
        const unsigned char *sync;
        if (p[0] == 0xF8 && p[1] == 0x72 && p[2] == 0x6F && p[3] == 0xBA) {
            sync = p;
        } else {
            sync = find_next_truehd_sync(p, end);
            if (sync == NULL) break;
        }
        p = sync;

        int rate = p[4] >> 4;
        int size_hi = p[4] & 0x0F;
        int size_lo = p[5];
        int frame_size = (size_hi << 8 | size_lo) * 2;

        if (frame_size < 12 || sync + frame_size > end) {
            p += 1;
            continue;
        }

        int samplerate = truehd_samplerate[rate];
        if (samplerate <= 0) {
            p += 1;
            continue;
        }

        int ch_arrg = (p[6] >> 3) & 0x0F; // approximate position
        int channels = truehd_channels[ch_arrg];

        if (num_frames == 0) {
            first_samplerate = samplerate;
            first_channels = channels;
        } else if (samplerate != first_samplerate) {
            return -1;
        }

        sum_samples += samplerate * 0.04f;
        num_frames++;

        p = sync + frame_size;
    }

    if (num_frames == 0 || first_samplerate == 0) return -1;

    float duration = sum_samples / first_samplerate;
    *actual = (data_size * 8.0f) / duration / 1000.0f;
    *alleged = (float)first_samplerate * first_channels * 24 / 1000.0f;
    return 0;
}

static int process_atrac3(const unsigned char *data, size_t size, float *alleged, float *actual) {
    size_t tag_start = get_id3v2_size(data, size);
    size_t tag_end = get_apev2_size(data, size);
    size_t data_size = size - tag_start - tag_end;

    if (memcmp(data + tag_start, "EA3", 3) != 0) return -1;

    // Assume standard ATRAC3 parameters for Sony OMGA format
    int samplerate = 44100;
    int channels = 2;
    int samples_per_frame = 1024;
    int frame_size = 384; // for 132 kbps stereo

    if (data_size % frame_size != 0) return -1;

    unsigned int num_frames = data_size / frame_size;
    float duration = (float)num_frames * samples_per_frame / samplerate;
    float bitrate = (data_size * 8.0f) / duration / 1000.0f;

    *actual = bitrate;
    *alleged = bitrate; // Since lossy CBR
    return 0;
}

static int process_caf(const unsigned char *data, size_t size, float *alleged, float *actual) {
    MemReader *mr = mr_create(data, size);
    unsigned char buf[4];
    if (mr_read(mr, buf, 4) != 4 || memcmp(buf, "caff", 4) != 0) {
        mr_destroy(mr);
        return -1;
    }
    uint16_t version = read16be_inline(mr->data + mr->pos); mr->pos += 2;
    uint16_t flags = read16be_inline(mr->data + mr->pos); mr->pos += 2;
    if (version != 1) {
        mr_destroy(mr);
        return -1;
    }
    double sample_rate = 0.0;
    uint32_t channels = 0;
    uint32_t bits_per_sample = 0;
    uint32_t bytes_per_packet = 0;
    uint32_t frames_per_packet = 0;
    size_t data_size = 0;
    int is_alac = 0;

    while (mr->pos < size) {
        unsigned char chunk_type[4];
        if (mr_read(mr, chunk_type, 4) != 4) break;
        uint64_t chunk_size = read64be_inline(mr->data + mr->pos); mr->pos += 8;

        if (memcmp(chunk_type, "desc", 4) == 0) {
            sample_rate = read_double_be(mr->data + mr->pos); mr->pos += 8;
            unsigned char format_id[4];
            mr_read(mr, format_id, 4);
            if (memcmp(format_id, "alac", 4) == 0) is_alac = 1;
            else if (memcmp(format_id, "lpcm", 4) != 0) {
                mr_destroy(mr);
                return -1;
            }
            uint32_t format_flags = read32be_inline(mr->data + mr->pos); mr->pos += 4;
            bytes_per_packet = read32be_inline(mr->data + mr->pos); mr->pos += 4;
            frames_per_packet = read32be_inline(mr->data + mr->pos); mr->pos += 4;
            channels = read32be_inline(mr->data + mr->pos); mr->pos += 4;
            bits_per_sample = read32be_inline(mr->data + mr->pos); mr->pos += 4;
            if (bytes_per_packet == 0) {
                mr_destroy(mr);
                return -1; // VBR not supported
            }
        } else if (memcmp(chunk_type, "data", 4) == 0) {
            uint32_t edit_count = read32be_inline(mr->data + mr->pos); mr->pos += 4;
            data_size = chunk_size - 4;
        } else {
            mr_skip(mr, chunk_size);
        }
    }

    if (sample_rate == 0.0 || channels == 0 || bits_per_sample == 0 || data_size == 0 || frames_per_packet == 0) {
        mr_destroy(mr);
        return -1;
    }

    double total_frames = (double)data_size / bytes_per_packet;
    float duration = (float)(total_frames * frames_per_packet / sample_rate);
    *alleged = (float)sample_rate * channels * bits_per_sample / 1000.0f;
    *actual = (data_size * 8.0f) / duration / 1000.0f;
    mr_destroy(mr);
    return 0;
}

static int process_dsf(const unsigned char *data, size_t size, float *alleged, float *actual) {
    if (memcmp(data, "DSD ", 4) != 0) return -1;
    uint64_t file_size = read64le_inline(data + 4);
    uint64_t fmt_ptr = read64le_inline(data + 12);
    uint64_t meta_ptr = read64le_inline(data + 20);
    if (fmt_ptr != 28) return -1;

    const unsigned char *fmt = data + 28;
    if (memcmp(fmt, "fmt ", 4) != 0) return -1;
    uint64_t fmt_size = read64le_inline(fmt + 4);
    if (fmt_size != 28) return -1;
    uint32_t ver = read32le_inline(fmt + 12);
    if (ver != 1) return -1;
    uint32_t fmt_id = read32le_inline(fmt + 16);
    if (fmt_id != 0) return -1;
    uint32_t ch_type = read32le_inline(fmt + 20);
    uint32_t channels = read32le_inline(fmt + 24);
    uint32_t samplerate = read32le_inline(fmt + 28);
    uint32_t bits = read32le_inline(fmt + 32);
    uint64_t sample_count = read64le_inline(fmt + 36);
    uint32_t block_size = read32le_inline(fmt + 44);
    if (block_size != 4096) return -1;

    size_t data_start = 28 + 12 + 28; // 68
    size_t data_end = meta_ptr != 0 ? meta_ptr : size;
    size_t data_size = data_end - data_start;

    if (sample_count == 0) {
        sample_count = data_size * 8 / channels / bits;
    }

    if (samplerate == 0 || channels == 0 || bits == 0 || sample_count == 0) return -1;

    float duration = (float)sample_count / samplerate;
    *alleged = (float)samplerate * channels * bits / 1000.0f;
    *actual = (data_size * 8.0f) / duration / 1000.0f;
    return 0;
}

static int process_wavpack(const unsigned char *data, size_t size, float *alleged, float *actual) {
    MemReader *mr = mr_create(data, size);
    unsigned char buf[32];
    if (mr_read(mr, buf, 32) != 32 || memcmp(buf, "wvpk", 4) != 0) {
        mr_destroy(mr);
        return -1;
    }
    uint32_t block_size = read32le_inline(buf + 4);
    uint16_t version = read16le_inline(buf + 8);
    uint8_t track_no = buf[10];
    uint8_t index_no = buf[11];
    uint32_t total_samples32 = read32le_inline(buf + 12);
    uint64_t total_samples = total_samples32;
    if (total_samples32 == 0xFFFFFFFF) total_samples = 0; // unknown
    uint32_t block_index = read32le_inline(buf + 16);
    uint32_t block_samples = read32le_inline(buf + 20);
    uint32_t flags = read32le_inline(buf + 24);
    uint32_t crc = read32le_inline(buf + 28);

    int bytes_per_sample = ((flags >> 4) & 3) + 1;
    int bits = bytes_per_sample * 8;
    bool mono = (flags & 1) == 0;
    int channels = mono ? 1 : 2;
    bool hybrid = (flags & 8) != 0;
    int shift = (flags >> 13) & 0x1F;
    int samplerate_idx = (flags >> 23) & 0xF;
    static const int samplerates[16] = {6000, 8000, 9600, 11025, 12000, 16000, 22050, 24000, 32000, 44100, 48000, 64000, 88200, 96000, 192000, 0};
    int samplerate = samplerates[samplerate_idx];
    if (samplerate == 0) {
        mr_destroy(mr);
        return -1;
    }

    if (total_samples == 0) {
        total_samples = 0;
        mr->pos = 0;
        while (mr->pos + 32 < size) {
            if (mr_read(mr, buf, 32) != 32 || memcmp(buf, "wvpk", 4) != 0) break;
            uint32_t b_samples = read32le_inline(buf + 20);
            total_samples += b_samples;
            uint32_t bs = read32le_inline(buf + 4);
            mr_skip(mr, bs);
        }
    }

    if (total_samples == 0) {
        mr_destroy(mr);
        return -1;
    }

    float duration = (float)total_samples / samplerate;
    *alleged = (float)samplerate * channels * bits / 1000.0f;
    *actual = (size * 8.0f) / duration / 1000.0f;
    mr_destroy(mr);
    return 0;
}

static int process_musepack(const unsigned char *data, size_t size, float *alleged, float *actual) {
    size_t tag_start = get_id3v2_size(data, size);
    size_t tag_end = get_apev2_size(data, size);
    size_t data_size = size - tag_start - tag_end;

    const unsigned char *p = data + tag_start;
    MemReader *mr = mr_create(p, data_size);
    int samplerate = 44100;
    int channels = 2;
    uint64_t total_samples = 0;
    float avg_bitrate = 0.0f;
    bool is_sv8 = memcmp(p, "MPCK", 4) == 0;
    if (is_sv8) {
        mr->pos = 0;
        while (mr->pos < data_size) {
            char key[2];
            if (mr_read(mr, key, 2) != 2) break;
            int size_byte = mr_getc(mr);
            if (size_byte == EOF) break;
            uint64_t packet_size = size_byte & 0x7F;
            int shift = 7;
            while (size_byte & 0x80) {
                size_byte = mr_getc(mr);
                if (size_byte == EOF) goto mpc_error;
                packet_size |= ((uint64_t)(size_byte & 0x7F) << shift);
                shift += 7;
            }
            size_t payload_start = mr->pos;
            if (key[0] == 'S' && key[1] == 'H') { // Stream Header
                uint8_t ver = mr_getc(mr);
                if (ver < 8) goto mpc_error;
                int profile = mr_getc(mr);
                uint32_t samples_hi = read32le_inline(mr->data + mr->pos); mr->pos += 4;
                int beg_silence = read_var_len(mr);
                uint16_t flags = read16le_inline(mr->data + mr->pos); mr->pos += 2;
                total_samples = ((uint64_t)samples_hi << 32) | read32le_inline(mr->data + mr->pos); mr->pos += 4;
                int sr_idx = (flags >> 13) & 7;
                static int sr[] = {44100, 48000, 37800, 32000, 0, 0, 0, 0};
                samplerate = sr[sr_idx];
                channels = ((flags >> 12) & 1) + 1;
            } else if (key[0] == 'S' && key[1] == 'E') { // Stream End
                // can have average bitrate, but calculate anyway
            }
            mr->pos = payload_start + packet_size;
        }
    } else if (memcmp(p, "MP+", 3) == 0 && (p[3] >> 4) == 1) { // SV7
        uint8_t ver = p[3] & 0x0F;
        if (ver != 7) return -1;
        total_samples = read32le_inline(p + 4);
        int intensity = p[8] >> 4;
        int ms = p[8] & 0x80;
        int profile = p[8] & 0x0F;
        samplerate = 44100;
        channels = 2;
    } else {
        mr_destroy(mr);
        return -1;
    }

    if (samplerate <= 0 || total_samples == 0 || channels <= 0) goto mpc_error;

    float duration = (float)total_samples / samplerate;
    *actual = (data_size * 8.0f) / duration / 1000.0f;
    *alleged = *actual; // VBR lossy, alleged = actual

    mr_destroy(mr);
    return 0;

mpc_error:
    mr_destroy(mr);
    return -1;
}

typedef struct {
#ifdef _WIN32
    HANDLE hFile;
    HANDLE hMapping;
#else
    int fd;
#endif
    unsigned char *data;
    size_t size;
} MappedFile;

static int map_file(const char *filename, MappedFile *mf) {
#ifdef _WIN32
    mf->hFile = CreateFileA(filename, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (mf->hFile == INVALID_HANDLE_VALUE) return -1;
    LARGE_INTEGER liSize;
    if (!GetFileSizeEx(mf->hFile, &liSize)) {
        CloseHandle(mf->hFile);
        return -1;
    }
    mf->size = (size_t)liSize.QuadPart;
    mf->hMapping = CreateFileMapping(mf->hFile, NULL, PAGE_READONLY, 0, 0, NULL);
    if (mf->hMapping == NULL) {
        CloseHandle(mf->hFile);
        return -1;
    }
    mf->data = (unsigned char *)MapViewOfFile(mf->hMapping, FILE_MAP_READ, 0, 0, 0);
    if (mf->data == NULL) {
        CloseHandle(mf->hMapping);
        CloseHandle(mf->hFile);
        return -1;
    }
#else
    mf->fd = open(filename, O_RDONLY);
    if (mf->fd == -1) return -1;
    struct stat st;
    if (fstat(mf->fd, &st) == -1) {
        close(mf->fd);
        return -1;
    }
    mf->size = (size_t)st.st_size;
    mf->data = (unsigned char *)mmap(NULL, mf->size, PROT_READ, MAP_SHARED, mf->fd, 0);
    if (mf->data == MAP_FAILED) {
        close(mf->fd);
        return -1;
    }
#endif
    return 0;
}

static void unmap_file(MappedFile *mf) {
#ifdef _WIN32
    if (mf->data) UnmapViewOfFile(mf->data);
    if (mf->hMapping != NULL) CloseHandle(mf->hMapping);
    if (mf->hFile != INVALID_HANDLE_VALUE) CloseHandle(mf->hFile);
#else
    if (mf->data && mf->data != MAP_FAILED) munmap(mf->data, mf->size);
    if (mf->fd != -1) close(mf->fd);
#endif
}

#define NUM_FORMATS (18 + 2)
static const char* format_names[NUM_FORMATS] = {
    "mp3", "wav", "flac", "opus", "aac", "ac3", "ogg", "m4a", "wma", "aiff", "ape", "raw", "dts", "eac3", "truehd", "atrac3", "caf", "dsf", "wavpack", "musepack"
};

static int get_format_idx(const char* format) {
    if (format == NULL) return -1;
    for (int i = 0; i < NUM_FORMATS; i++) {
        if (strcmp(format, format_names[i]) == 0) return i;
    }
    if (strcmp(format, "mp4") == 0) return 7; // m4a
    if (strcmp(format, "aif") == 0) return 9; // aiff
    if (strcmp(format, "wv") == 0) return 18; // wavpack
    if (strcmp(format, "mpc") == 0) return 19; // musepack
    return -1;
}

typedef struct {
    uint64_t total_files;
    uint64_t total_size;
    double total_map_time;
    double total_detect_time;
    double total_process_time;
    uint64_t format_counts[NUM_FORMATS];
    double format_process_times[NUM_FORMATS];
} BenchmarkStats;

static double get_time() {
#ifdef _WIN32
    LARGE_INTEGER freq, counter;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&counter);
    return (double)counter.QuadPart / freq.QuadPart;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
#endif
}

static void print_help(const char *prog) {
    printf("Usage: %s [options] <audio_file_or_dir>\n", prog);
    printf("Options:\n");
    printf("  -b          Run in benchmark mode\n");
    printf("  -f          Enable fast mode\n");
    printf("  -a          Enable approximate CBR mode\n");
    printf("  --fake-only Only output JSON for files detected as fakes (actual < alleged * %.1f)\n", FAKE_THRESHOLD);
    printf("  --delete-fakes Delete files detected as fakes\n");
    printf("  -q          Suppress output\n");
    printf("  -h          Show this help message\n");
}

static void process_file(const char *path, int *is_first_ptr, bool benchmark, BenchmarkStats *stats, bool fast_mode, bool approximate_cbr, bool fake_only, bool delete_fakes, bool quiet) {
    MappedFile mf;
    double t0, t1, t2, t3;
    if (benchmark) {
        t0 = get_time();
    }
    if (map_file(path, &mf) != 0) return;
    if (benchmark) {
        t1 = get_time();
    }
    if (mf.size < 4) goto cleanup;

    const char *format = NULL;
    if (memcmp(mf.data, "RIFF", 4) == 0 && mf.size >= 12 && memcmp(mf.data + 8, "WAVE", 4) == 0) {
        format = "wav";
    } else if (memcmp(mf.data, "fLaC", 4) == 0) {
        format = "flac";
    } else if (memcmp(mf.data, "FORM", 4) == 0 && mf.size >= 12 && memcmp(mf.data + 8, "AIFF", 4) == 0) {
        format = "aiff";
    } else if (memcmp(mf.data, "MAC ", 4) == 0) {
        format = "ape";
    } else if (memcmp(mf.data, asf_header_guid, 16) == 0) {
        format = "wma";
    } else if (memcmp(mf.data + 4, "ftyp", 4) == 0) {
        format = "m4a";
    } else if (memcmp(mf.data, "OggS", 4) == 0) {
        if (mf.size >= 47 && memcmp(mf.data + 28, "OpusHead", 8) == 0) {
            format = "opus";
        } else if (mf.size >= 35 && mf.data[28] == 1 && memcmp(mf.data + 29, "vorbis", 6) == 0) {
            format = "ogg";
        }
    } else if (memcmp(mf.data, "ID3", 3) == 0 || (mf.data[0] == 0xFF && (mf.data[1] & 0xE0) == 0xE0)) {
        format = "mp3";
    } else if (mf.data[0] == 0xFF && (mf.data[1] & 0xF0) == 0xF0) {
        format = "aac";
    } else if (mf.data[0] == 0x0B && mf.data[1] == 0x77) {
        unsigned char temp[6];
        memcpy(temp, mf.data + 2, 6);
        int bsid = (temp[4] >> 3) & 0x1F;
        if (bsid == 8) format = "ac3";
        else if (bsid == 16) format = "eac3";
    } else if (memcmp(mf.data, "\x7F\xFE\x80\x01", 4) == 0) {
        format = "dts";
    } else if (memcmp(mf.data, "\xF8\x72\x6F\xBA", 4) == 0) {
        format = "truehd";
    } else if (memcmp(mf.data, "EA3", 3) == 0) {
        format = "atrac3";
    } else if (memcmp(mf.data, "caff", 4) == 0) {
        format = "caf";
    } else if (memcmp(mf.data, "DSD ", 4) == 0) {
        format = "dsf";
    } else if (memcmp(mf.data, "wvpk", 4) == 0) {
        format = "wavpack";
    } else if (memcmp(mf.data, "MPCK", 4) == 0 || (memcmp(mf.data, "MP+", 3) == 0 && (mf.data[3] >> 4) == 1)) {
        format = "musepack";
    }

    char lower_ext[10] = {0};
    const char *ext = strrchr(path, '.');
    if (ext) {
        ext++;
        strncpy(lower_ext, ext, 9);
        for (char *p = lower_ext; *p; p++) *p = tolower(*p);
    }

    if (format == NULL) {
        if (strcmp(lower_ext, "raw") == 0 || strcmp(lower_ext, "pcm") == 0) {
            format = "raw";
        } else if (strcmp(lower_ext, "dts") == 0) {
            format = "dts";
        } else if (strcmp(lower_ext, "eac3") == 0 || strcmp(lower_ext, "ec3") == 0) {
            format = "eac3";
        } else if (strcmp(lower_ext, "thd") == 0) {
            format = "truehd";
        } else if (strcmp(lower_ext, "at3") == 0) {
            format = "atrac3";
        } else if (strcmp(lower_ext, "caf") == 0) {
            format = "caf";
        } else if (strcmp(lower_ext, "dsf") == 0) {
            format = "dsf";
        } else if (strcmp(lower_ext, "wv") == 0) {
            format = "wavpack";
        } else if (strcmp(lower_ext, "mpc") == 0) {
            format = "musepack";
        }
    }

    if (benchmark) {
        t2 = get_time();
    }

    if (format == NULL) goto cleanup;

    float alleged_bitrate = 0.0f;
    float actual_bitrate = 0.0f;
    int ret = -1;

    if (strcmp(format, "mp3") == 0) {
        ret = process_mp3(mf.data, mf.size, &alleged_bitrate, &actual_bitrate, fast_mode, approximate_cbr);
    } else if (strcmp(format, "wav") == 0) {
        ret = process_wav(mf.data, mf.size, &alleged_bitrate, &actual_bitrate);
    } else if (strcmp(format, "flac") == 0) {
        ret = process_flac(mf.data, mf.size, &alleged_bitrate, &actual_bitrate);
    } else if (strcmp(format, "opus") == 0) {
        ret = process_opus(mf.data, mf.size, &alleged_bitrate, &actual_bitrate);
    } else if (strcmp(format, "aac") == 0) {
        ret = process_aac(mf.data, mf.size, &alleged_bitrate, &actual_bitrate);
    } else if (strcmp(format, "ac3") == 0) {
        ret = process_ac3(mf.data, mf.size, &alleged_bitrate, &actual_bitrate);
    } else if (strcmp(format, "ogg") == 0) {
        ret = process_ogg(mf.data, mf.size, &alleged_bitrate, &actual_bitrate);
    } else if (strcmp(format, "m4a") == 0 || strcmp(format, "mp4") == 0) {
        ret = process_m4a(mf.data, mf.size, &alleged_bitrate, &actual_bitrate);
    } else if (strcmp(format, "wma") == 0) {
        ret = process_wma(mf.data, mf.size, &alleged_bitrate, &actual_bitrate);
    } else if (strcmp(format, "aiff") == 0 || strcmp(format, "aif") == 0) {
        ret = process_aiff(mf.data, mf.size, &alleged_bitrate, &actual_bitrate);
    } else if (strcmp(format, "ape") == 0) {
        ret = process_ape(mf.data, mf.size, &alleged_bitrate, &actual_bitrate);
    } else if (strcmp(format, "raw") == 0) {
        ret = process_raw(mf.data, mf.size, &alleged_bitrate, &actual_bitrate);
    } else if (strcmp(format, "dts") == 0) {
        ret = process_dts(mf.data, mf.size, &alleged_bitrate, &actual_bitrate);
    } else if (strcmp(format, "eac3") == 0) {
        ret = process_eac3(mf.data, mf.size, &alleged_bitrate, &actual_bitrate);
    } else if (strcmp(format, "truehd") == 0) {
        ret = process_truehd(mf.data, mf.size, &alleged_bitrate, &actual_bitrate);
    } else if (strcmp(format, "atrac3") == 0) {
        ret = process_atrac3(mf.data, mf.size, &alleged_bitrate, &actual_bitrate);
    } else if (strcmp(format, "caf") == 0) {
        ret = process_caf(mf.data, mf.size, &alleged_bitrate, &actual_bitrate);
    } else if (strcmp(format, "dsf") == 0) {
        ret = process_dsf(mf.data, mf.size, &alleged_bitrate, &actual_bitrate);
    } else if (strcmp(format, "wavpack") == 0) {
        ret = process_wavpack(mf.data, mf.size, &alleged_bitrate, &actual_bitrate);
    } else if (strcmp(format, "musepack") == 0) {
        ret = process_musepack(mf.data, mf.size, &alleged_bitrate, &actual_bitrate);
    }

    bool is_fake = false;
    if (ret == 0) {
        is_fake = (alleged_bitrate > 0 && actual_bitrate < alleged_bitrate * FAKE_THRESHOLD);
        if (benchmark) {
            t3 = get_time();
            int format_idx = get_format_idx(format);
            if (format_idx >= 0) {
                stats->total_files++;
                stats->total_size += mf.size;
                stats->total_map_time += t1 - t0;
                stats->total_detect_time += t2 - t1;
                stats->total_process_time += t3 - t2;
                stats->format_counts[format_idx]++;
                stats->format_process_times[format_idx] += t3 - t2;
            }
        } else {
            if (!quiet && (!fake_only || is_fake)) {
                if (*is_first_ptr) {
                    *is_first_ptr = 0;
                } else {
                    printf(",");
                }
                printf("{\"file\":\"%s\",\"alleged\":%f,\"actual\":%f}", path, alleged_bitrate, actual_bitrate);
            }
        }
    }

cleanup:
    unmap_file(&mf);
    if (ret == 0 && delete_fakes && is_fake) {
#ifdef _WIN32
        _unlink(path);
#else
        unlink(path);
#endif
    }
}

static void process_path(const char *path, int *is_first_ptr, bool benchmark, BenchmarkStats *stats, bool fast_mode, bool approximate_cbr, bool fake_only, bool delete_fakes, bool quiet) {
#ifdef _WIN32
    DWORD attr = GetFileAttributesA(path);
    if (attr == INVALID_FILE_ATTRIBUTES) return;
    if (attr & FILE_ATTRIBUTE_DIRECTORY) {
        char search_path[PATH_BUF_SIZE];
        snprintf(search_path, sizeof(search_path), "%s/*", path);
        WIN32_FIND_DATAA fd;
        HANDLE hFind = FindFirstFileA(search_path, &fd);
        if (hFind == INVALID_HANDLE_VALUE) return;
        do {
            if (strcmp(fd.cFileName, ".") == 0 || strcmp(fd.cFileName, "..") == 0) continue;
            char new_path[PATH_BUF_SIZE];
            snprintf(new_path, sizeof(new_path), "%s/%s", path, fd.cFileName);
            process_path(new_path, is_first_ptr, benchmark, stats, fast_mode, approximate_cbr, fake_only, delete_fakes, quiet);
        } while (FindNextFileA(hFind, &fd));
        FindClose(hFind);
    } else {
        process_file(path, is_first_ptr, benchmark, stats, fast_mode, approximate_cbr, fake_only, delete_fakes, quiet);
    }
#else
    struct stat st;
    if (stat(path, &st) != 0) return;
    if (S_ISDIR(st.st_mode)) {
        DIR *dir = opendir(path);
        if (!dir) return;
        struct dirent *ent;
        while ((ent = readdir(dir)) != NULL) {
            if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
            char new_path[PATH_BUF_SIZE];
            snprintf(new_path, sizeof(new_path), "%s/%s", path, ent->d_name);
            process_path(new_path, is_first_ptr, benchmark, stats, fast_mode, approximate_cbr, fake_only, delete_fakes, quiet);
        }
        closedir(dir);
    } else if (S_ISREG(st.st_mode)) {
        process_file(path, is_first_ptr, benchmark, stats, fast_mode, approximate_cbr, fake_only, delete_fakes, quiet);
    }
#endif
}

int main(int argc, char *argv[]) {
    if (argc < 2) {
        print_help(argv[0]);
        return 1;
    }

    bool benchmark = false;
    bool fast_mode = false;
    bool approximate_cbr = false;
    bool fake_only = false;
    bool delete_fakes = false;
    bool quiet = false;
    char *path = NULL;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-b") == 0) {
            benchmark = true;
        } else if (strcmp(argv[i], "-f") == 0) {
            fast_mode = true;
        } else if (strcmp(argv[i], "-a") == 0) {
            approximate_cbr = true;
        } else if (strcmp(argv[i], "--fake-only") == 0) {
            fake_only = true;
        } else if (strcmp(argv[i], "--delete-fakes") == 0) {
            delete_fakes = true;
        } else if (strcmp(argv[i], "-q") == 0) {
            quiet = true;
        } else if (strcmp(argv[i], "-h") == 0) {
            print_help(argv[0]);
            return 0;
        } else {
            path = argv[i];
        }
    }

    if (path == NULL) {
        print_help(argv[0]);
        return 1;
    }

    BenchmarkStats stats = {0};
    int is_first = 1;

    if (!benchmark && !quiet) {
        printf("[");
    }

    process_path(path, &is_first, benchmark, &stats, fast_mode, approximate_cbr, fake_only, delete_fakes, quiet);

    if (!benchmark && !quiet) {
        printf("]\n");
    } else if (benchmark && !quiet) {
        double total_t = stats.total_map_time + stats.total_detect_time + stats.total_process_time;
        printf("Total files processed: %llu\n", stats.total_files);
        printf("Total size processed: %llu bytes\n", stats.total_size);
        printf("Total time: %.3f seconds\n", total_t);
        if (total_t > 0) {
            printf("Throughput: %.3f MB/s\n", (double)stats.total_size / (1024 * 1024) / total_t);
            printf("Map time: %.3f s (%.1f%%)\n", stats.total_map_time, 100.0 * stats.total_map_time / total_t);
            printf("Detect time: %.3f s (%.1f%%)\n", stats.total_detect_time, 100.0 * stats.total_detect_time / total_t);
            printf("Process time: %.3f s (%.1f%%)\n", stats.total_process_time, 100.0 * stats.total_process_time / total_t);
        }
        printf("\nPer format benchmarks:\n");
        for (int i = 0; i < NUM_FORMATS; i++) {
            if (stats.format_counts[i] > 0) {
                double avg_time = stats.format_process_times[i] / stats.format_counts[i];
                printf("%s: %llu files, total process time %.3f s, avg %.3f ms/file\n",
                       format_names[i], stats.format_counts[i], stats.format_process_times[i], avg_time * 1000);
            }
        }
    }
    return 0;
}