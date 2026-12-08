#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t frame_interval_us;
    uint32_t total_frames;
    uint32_t width;
    uint32_t height;
    uint32_t audio_sample_rate;
    uint16_t audio_channels;
    uint16_t audio_bits_per_sample;
    uint16_t audio_block_align;
    bool mjpeg;
    bool pcm_audio;
} AviReaderInfo;

/* Opens an AVI and locates MJPEG video plus optional mono PCM audio. */
bool avi_reader_open(const char *path, AviReaderInfo *info);
/* Returns the next JPEG frame; its memory remains valid until the next call. */
bool avi_reader_next(const uint8_t **jpeg, size_t *jpeg_size);
/* Returns PCM bytes encountered before the most recently returned frame. */
bool avi_reader_take_audio(const uint8_t **pcm, size_t *pcm_size);
/* Positions the next read at a zero-based video frame. */
bool avi_reader_seek_begin(uint32_t frame);
/* Returns 0 while pending, 1 when positioned, and -1 on malformed/read failure. */
int avi_reader_seek_step(uint16_t chunk_budget);
bool avi_reader_seek_frame(uint32_t frame);
uint32_t avi_reader_frames_read(void);
void avi_reader_close(void);
