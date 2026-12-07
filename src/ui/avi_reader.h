#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t frame_interval_us;
    uint32_t total_frames;
    uint32_t width;
    uint32_t height;
    bool mjpeg;
} AviReaderInfo;

/* Opens an AVI from the SD card and locates its MJPEG movie stream. */
bool avi_reader_open(const char *path, AviReaderInfo *info);
/* Returns the next JPEG frame; its memory remains valid until the next call. */
bool avi_reader_next(const uint8_t **jpeg, size_t *jpeg_size);
/* Positions the next read at a zero-based video frame. */
bool avi_reader_seek_frame(uint32_t frame);
uint32_t avi_reader_frames_read(void);
void avi_reader_close(void);
