#ifndef FILTERS_H
#define FILTERS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define FILTERS_MAX_WINDOW 64

typedef struct {
    float  buffer[FILTERS_MAX_WINDOW];
    size_t size;
    size_t idx;
    size_t count;
} moving_avg_t;

typedef struct {
    float alpha;
    float prev;
    bool  initialized;
} exp_avg_t;

typedef exp_avg_t lowpass_t;

typedef struct {
    float  buffer[FILTERS_MAX_WINDOW];
    size_t size;
    size_t count;
    size_t idx;
} median_t;

void  filters_moving_avg_init(moving_avg_t *f, size_t window);
float filters_moving_avg_update(moving_avg_t *f, float value);

void  filters_exp_avg_init(exp_avg_t *f, float alpha);
float filters_exp_avg_update(exp_avg_t *f, float value);

void  filters_lowpass_init(lowpass_t *f, float alpha);
float filters_lowpass_update(lowpass_t *f, float value);

void  filters_median_init(median_t *f, size_t window);
float filters_median_update(median_t *f, float value);

#endif /* FILTERS_H */
