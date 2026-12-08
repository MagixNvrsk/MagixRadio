/**
 * Streaming AVI reader for MJPEG video with optional PCM audio.
 * Only one JPEG frame and the audio chunks between frames are buffered.
 */
#include "avi_reader.h"
#include "hal.h"

#include <stdlib.h>
#include <string.h>

#ifdef RADIO_ESP32
#include <esp_heap_caps.h>
#endif

static HalSdArchivo *file;
static uint32_t file_size;
static uint32_t movi_pos;
static uint32_t movi_end;
static uint32_t next_pos;
static uint32_t frame_interval_us;
static uint32_t total_frames;
static uint32_t frames_read;
static uint32_t seek_pos;
static uint32_t seek_found;
static uint32_t seek_target;
static bool seek_active;
static uint8_t *frame_data;
static size_t frame_capacity;
static uint8_t *audio_data;
static size_t audio_capacity;
static size_t audio_size;
static int video_stream_index;
static int audio_stream_index;
static int stream_count;
static AviReaderInfo info;

static uint16_t le16(const uint8_t *p)
{
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static bool read_at(uint32_t pos, void *dst, size_t n)
{
    return file != NULL && pos <= file_size && n <= file_size - pos &&
           hal_sd_archivo_seek(file, pos) &&
           hal_sd_archivo_leer(file, dst, n) == n;
}

static bool id_is(const uint8_t *id, const char *text)
{
    return memcmp(id, text, 4) == 0;
}

static bool stream_chunk(const uint8_t *id, int index, char a, char b)
{
    if (index < 0 || index > 99) return false;
    return id[0] == (uint8_t)('0' + index / 10) &&
           id[1] == (uint8_t)('0' + index % 10) &&
           id[2] == (uint8_t)a && id[3] == (uint8_t)b;
}

static void scan_header(uint32_t start, uint32_t end, unsigned depth, int stream_index)
{
    if (depth > 4) return;
    uint32_t pos = start;
    uint8_t h[12];
    while (pos <= end && end - pos >= 8) {
        if (!read_at(pos, h, 8)) return;
        uint32_t size = le32(h + 4);
        uint32_t payload = pos + 8;
        uint64_t next64 = (uint64_t)payload + size + (size & 1U);
        if (next64 > end || next64 > file_size) return;
        uint32_t next = (uint32_t)next64;

        if (id_is(h, "avih") && size >= 40) {
            uint8_t avih[40];
            if (!read_at(payload, avih, sizeof(avih))) return;
            frame_interval_us = le32(avih);
            total_frames = le32(avih + 16);
            info.width = le32(avih + 32);
            info.height = le32(avih + 36);
        } else if (id_is(h, "strh") && size >= 8) {
            uint8_t strh[56] = {0};
            size_t amount = size < sizeof(strh) ? size : sizeof(strh);
            if (!read_at(payload, strh, amount)) return;
            if (id_is(strh, "vids")) {
                video_stream_index = stream_index;
                if (id_is(strh + 4, "MJPG") || id_is(strh + 4, "mjpg") ||
                    id_is(strh + 4, "JPEG")) {
                    info.mjpeg = true;
                }
            } else if (id_is(strh, "auds")) {
                audio_stream_index = stream_index;
            }
        } else if (id_is(h, "strf") && stream_index >= 0) {
            if (stream_index == audio_stream_index && size >= 16) {
                uint8_t wave[16];
                if (!read_at(payload, wave, sizeof(wave))) return;
                uint16_t format = le16(wave);
                info.audio_channels = le16(wave + 2);
                info.audio_sample_rate = le32(wave + 4);
                info.audio_block_align = le16(wave + 12);
                info.audio_bits_per_sample = le16(wave + 14);
                info.pcm_audio = format == 1 &&
                    info.audio_channels == 1 &&
                    (info.audio_sample_rate == 22050 || info.audio_sample_rate == 44100) &&
                    info.audio_bits_per_sample == 16 &&
                    info.audio_block_align == 2;
            } else if (stream_index == video_stream_index && size >= 20) {
                uint8_t strf[20];
                if (!read_at(payload, strf, sizeof(strf))) return;
                if (id_is(strf + 16, "MJPG") || id_is(strf + 16, "mjpg") ||
                    id_is(strf + 16, "JPEG")) {
                    info.mjpeg = true;
                    if (info.width == 0) info.width = le32(strf + 4);
                    if (info.height == 0) info.height = le32(strf + 8);
                }
            }
        } else if (id_is(h, "LIST") && size >= 4 && read_at(payload, h + 8, 4)) {
            if (id_is(h + 8, "strl")) {
                int index = stream_count++;
                scan_header(payload + 4, payload + size, depth + 1, index);
            } else if (id_is(h + 8, "hdrl")) {
                scan_header(payload + 4, payload + size, depth + 1, -1);
            } else if (id_is(h + 8, "movi")) {
                movi_pos = payload + 4;
                movi_end = payload + size;
            }
        }
        pos = next;
    }
}

static bool reserve_frame(size_t needed)
{
    if (needed <= frame_capacity) return true;
#ifdef RADIO_ESP32
    uint8_t *next = (uint8_t *)heap_caps_malloc(needed, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (next == NULL) next = (uint8_t *)malloc(needed);
#else
    uint8_t *next = (uint8_t *)malloc(needed);
#endif
    if (next == NULL) return false;
    if (frame_data != NULL) free(frame_data);
    frame_data = next;
    frame_capacity = needed;
    return true;
}

static bool reserve_audio(size_t needed)
{
    if (needed <= audio_capacity) return true;
#ifdef RADIO_ESP32
    uint8_t *next = (uint8_t *)heap_caps_malloc(needed, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (next == NULL) next = (uint8_t *)malloc(needed);
#else
    uint8_t *next = (uint8_t *)malloc(needed);
#endif
    if (next == NULL) return false;
    if (audio_data != NULL) free(audio_data);
    audio_data = next;
    audio_capacity = needed;
    return true;
}

void avi_reader_close(void)
{
    if (file != NULL) {
        hal_sd_archivo_cerrar(file);
        file = NULL;
    }
    if (frame_data != NULL) {
        free(frame_data);
        frame_data = NULL;
    }
    if (audio_data != NULL) {
        free(audio_data);
        audio_data = NULL;
    }
    frame_capacity = audio_capacity = audio_size = 0;
    file_size = movi_pos = movi_end = next_pos = 0;
    seek_pos = seek_found = seek_target = 0;
    seek_active = false;
    frame_interval_us = 40000;
    total_frames = frames_read = 0;
    video_stream_index = 0;
    audio_stream_index = -1;
    stream_count = 0;
    memset(&info, 0, sizeof(info));
}

bool avi_reader_open(const char *path, AviReaderInfo *out)
{
    avi_reader_close();
    file = hal_sd_archivo_abrir(path);
    if (file == NULL) return false;
    file_size = hal_sd_archivo_tamano(file);
    uint8_t riff[12];
    if (file_size < sizeof(riff) || !read_at(0, riff, sizeof(riff)) ||
        !id_is(riff, "RIFF") || !id_is(riff + 8, "AVI ")) {
        avi_reader_close();
        return false;
    }

    frame_interval_us = 40000;
    scan_header(12, file_size, 0, -1);
    if (movi_pos == 0 || movi_end <= movi_pos) {
        avi_reader_close();
        return false;
    }
    next_pos = movi_pos;
    info.frame_interval_us = frame_interval_us;
    info.total_frames = total_frames;
    if (!info.mjpeg) {
        avi_reader_close();
        return false;
    }
    if (out != NULL) *out = info;
    return true;
}

bool avi_reader_next(const uint8_t **jpeg, size_t *jpeg_size)
{
    if (file == NULL || jpeg == NULL || jpeg_size == NULL) return false;
    uint8_t h[12];
    while (next_pos <= movi_end && movi_end - next_pos >= 8) {
        uint32_t pos = next_pos;
        if (!read_at(pos, h, 8)) return false;
        uint32_t size = le32(h + 4);
        uint32_t payload = pos + 8;
        uint64_t end64 = (uint64_t)payload + size + (size & 1U);
        if (end64 > movi_end || end64 > file_size) return false;
        next_pos = (uint32_t)end64;

        if (id_is(h, "LIST") && size >= 4) {
            if (!read_at(payload, h + 8, 4)) return false;
            if (id_is(h + 8, "rec ")) next_pos = payload + 4;
            continue;
        }

        if (info.pcm_audio && stream_chunk(h, audio_stream_index, 'w', 'b') && size > 0) {
            if (size <= 65536 && audio_size <= 65536 - size &&
                reserve_audio(audio_size + size) &&
                read_at(payload, audio_data + audio_size, size)) {
                audio_size += size;
            }
            continue;
        }

        if (stream_chunk(h, video_stream_index, 'd', 'c') ||
            stream_chunk(h, video_stream_index, 'd', 'b')) {
            if (size < 4 || size > 2U * 1024U * 1024U || !reserve_frame(size)) continue;
            if (!read_at(payload, frame_data, size)) return false;
            if (frame_data[0] != 0xFF || frame_data[1] != 0xD8) continue;
            *jpeg = frame_data;
            *jpeg_size = size;
            ++frames_read;
            return true;
        }
    }
    return false;
}

bool avi_reader_take_audio(const uint8_t **pcm, size_t *pcm_size)
{
    if (pcm == NULL || pcm_size == NULL) return false;
    *pcm = audio_data;
    *pcm_size = audio_size;
    audio_size = 0;
    return *pcm_size > 0;
}

bool avi_reader_seek_begin(uint32_t frame)
{
    if (file == NULL || movi_pos == 0 || movi_end <= movi_pos) return false;
    if (total_frames > 0 && frame >= total_frames) frame = total_frames - 1;
    audio_size = 0;
    seek_pos = movi_pos;
    seek_found = 0;
    seek_target = frame;
    seek_active = true;
    return true;
}

/* Scan a bounded number of AVI chunks per call so LVGL keeps servicing input. */
int avi_reader_seek_step(uint16_t chunk_budget)
{
    if (!seek_active || file == NULL) return -1;
    if (chunk_budget == 0) chunk_budget = 1;
    uint8_t h[12];
    while (chunk_budget-- > 0 && seek_pos <= movi_end && movi_end - seek_pos >= 8) {
        uint32_t pos = seek_pos;
        if (!read_at(pos, h, 8)) { seek_active = false; return -1; }
        uint32_t size = le32(h + 4);
        uint32_t payload = pos + 8;
        uint64_t end64 = (uint64_t)payload + size + (size & 1U);
        if (end64 > movi_end || end64 > file_size) { seek_active = false; return -1; }
        uint32_t next = (uint32_t)end64;

        if (id_is(h, "LIST") && size >= 4) {
            if (!read_at(payload, h + 8, 4)) { seek_active = false; return -1; }
            if (id_is(h + 8, "rec ")) {
                seek_pos = payload + 4;
                continue;
            }
        } else if (stream_chunk(h, video_stream_index, 'd', 'c') ||
                   stream_chunk(h, video_stream_index, 'd', 'b')) {
            if (seek_found == seek_target) {
                next_pos = pos;
                frames_read = seek_target;
                seek_active = false;
                return 1;
            }
            ++seek_found;
        }
        seek_pos = next;
    }
    if (seek_pos > movi_end || movi_end - seek_pos < 8) {
        seek_active = false;
        return -1;
    }
    return 0;
}

bool avi_reader_seek_frame(uint32_t frame)
{
    if (!avi_reader_seek_begin(frame)) return false;
    int result;
    do { result = avi_reader_seek_step(256); } while (result == 0);
    return result > 0;
}

uint32_t avi_reader_frames_read(void)
{
    return frames_read;
}
