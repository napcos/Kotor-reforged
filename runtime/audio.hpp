// Sound of movies: given bit by bit, heard as time passes. What comes late is skipped, so it stays with the clock.
#pragma once
#include "guest.hpp"
u32 feed_open(int channels, int rate);
void feed_push(u32 feed, const float *samples, size_t frames);     // the channels interleaved
void feed_play(u32 feed, bool on);
void feed_volume(u32 feed, float volume);
void feed_close(u32 feed);
