/**
 * Small streaming AVI reader for MJPEG video frames.
 * It never loads the complete AVI into memory; only one JPEG frame is kept.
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
static uint8_t *frame_data;
static size_t frame_capacity;
static AviReaderInfo info;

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

static void scan_header(uint32_t start, uint32_t end, unsigned depth)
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
        } else if (id_is(h, "strh") && size >= 8 && read_at(payload, h, 8)) {
            if (id_is(h, "vids") &&
                (id_is(h + 4, "MJPG") || id_is(h + 4, "mjpg") || id_is(h + 4, "JPEG")))
                info.mjpeg = true;
        } else if (id_is(h, "strf") && size >= 20) {
            uint8_t strf[20];
            if (read_at(payload, strf, sizeof(strf)) &&
                (id_is(strf + 16, "MJPG") || id_is(strf + 16, "mjpg") ||
                 id_is(strf + 16, "JPEG"))) {
                info.mjpeg = true;
                if (info.width == 0) info.width = le32(strf + 4);
                if (info.height == 0) info.height = le32(strf + 8);
            }
        } else if (id_is(h, "LIST") && size >= 4 && read_at(payload, h + 8, 4)) {
            if (id_is(h + 8, "strl")) {
                scan_header(payload + 4, payload + size, depth + 1);
            } else if (id_is(h + 8, "hdrl")) {
                scan_header(payload + 4, payload + size, depth + 1);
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
    frame_capacity = 0;
    file_size = movi_pos = movi_end = next_pos = 0;
    frame_interval_us = 40000;
    total_frames = frames_read = 0;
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
    scan_header(12, file_size, 0);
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

        /* Stream 00, compressed video frame: 00dc or 00db. */
        if (h[0] == '0' && h[1] == '0' &&
            ((h[2] == 'd' && h[3] == 'c') || (h[2] == 'd' && h[3] == 'b'))) {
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

bool avi_reader_seek_frame(uint32_t frame)
{
    if (file == NULL || movi_pos == 0 || movi_end <= movi_pos) return false;
    if (total_frames > 0 && frame >= total_frames) frame = total_frames - 1;

    uint32_t pos = movi_pos;
    uint32_t found = 0;
    uint8_t h[12];
    while (pos <= movi_end && movi_end - pos >= 8) {
        if (!read_at(pos, h, 8)) return false;
        uint32_t size = le32(h + 4);
        uint32_t payload = pos + 8;
        uint64_t end64 = (uint64_t)payload + size + (size & 1U);
        if (end64 > movi_end || end64 > file_size) return false;
        uint32_t next = (uint32_t)end64;

        if (id_is(h, "LIST") && size >= 4) {
            if (!read_at(payload, h + 8, 4)) return false;
            if (id_is(h + 8, "rec ")) {
                pos = payload + 4;
                continue;
            }
        } else if (h[0] == '0' && h[1] == '0' &&
                   ((h[2] == 'd' && h[3] == 'c') || (h[2] == 'd' && h[3] == 'b'))) {
            if (found == frame) {
                next_pos = pos;
                frames_read = frame;
                return true;
            }
            ++found;
        }
        pos = next;
    }
    return false;
}

uint32_t avi_reader_frames_read(void)
{
    return frames_read;
}
