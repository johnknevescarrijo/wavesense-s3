#include "motion_detector.h"
#include <math.h>
#include <string.h>

static float clampf(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

const char *motion_state_to_str(motion_state_t state) {
    switch (state) {
        case MOTION_STATE_CALIBRATING: return "CALIBRATING";
        case MOTION_STATE_IDLE:        return "IDLE";
        case MOTION_STATE_PRESENCE:    return "PRESENCE";
        case MOTION_STATE_MOTION:      return "MOTION";
        default:                       return "IDLE";
    }
}

void motion_detector_init(motion_detector_t *m, size_t window, float threshold, size_t min_events) {
    if (m == NULL) {
        return;
    }
    memset(m, 0, sizeof(*m));
    m->threshold  = clampf(threshold, MOTION_THRESHOLD_MIN, MOTION_THRESHOLD_MAX);
    m->window     = window;
    m->min_events = min_events;
    m->state      = MOTION_STATE_CALIBRATING;
    filters_moving_avg_init(&m->energy_avg, window);
    filters_exp_avg_init(&m->baseline_avg, 0.05f);
}

void motion_detector_set_threshold(motion_detector_t *m, float threshold) {
    if (m == NULL) {
        return;
    }
    m->threshold = clampf(threshold, MOTION_THRESHOLD_MIN, MOTION_THRESHOLD_MAX);
}

static void extract_subcarriers(motion_detector_t *m) {
    size_t pairs = m->csi.length / 2;
    if (pairs == 0) {
        memset(m->subcarriers, 0, sizeof(m->subcarriers));
        return;
    }
    for (size_t k = 0; k < TELEMETRY_SUBCARRIERS; k++) {
        size_t idx = (k * pairs) / TELEMETRY_SUBCARRIERS;
        if (idx >= pairs) {
            idx = pairs - 1;
        }
        float imag = (float)m->csi.current[idx * 2];
        float real = (float)m->csi.current[idx * 2 + 1];
        m->subcarriers[k] = sqrtf(imag * imag + real * real);
    }
}

void motion_detector_set_csi(motion_detector_t *m, const int8_t *csi, size_t length, int8_t rssi) {
    (void)rssi;
    if (m == NULL || csi == NULL || length < 2) {
        return;
    }

    if (length > CSI_SUBCARRIER_MAX) {
        length = CSI_SUBCARRIER_MAX;
    }

    if (m->csi.has_previous && m->csi.length == length) {
        memcpy(m->csi.previous, m->csi.current, sizeof(int8_t) * length);
        memcpy(m->csi.current, csi, sizeof(int8_t) * length);
    } else {
        memcpy(m->csi.previous, csi, sizeof(int8_t) * length);
        memcpy(m->csi.current, csi, sizeof(int8_t) * length);
        m->csi.length       = length;
        m->csi.has_previous = true;
    }

    extract_subcarriers(m);
}

float motion_detector_compute_energy(motion_detector_t *m) {
    if (m == NULL || !m->csi.has_previous || m->csi.length < 2) {
        return 0.0f;
    }

    float energy = 0.0f;
    size_t pairs = 0;
    for (size_t i = 0; i + 1 < m->csi.length; i += 2) {
        float c_imag = (float)m->csi.current[i];
        float c_real = (float)m->csi.current[i + 1];
        float p_imag = (float)m->csi.previous[i];
        float p_real = (float)m->csi.previous[i + 1];

        float amp_curr = sqrtf(c_imag * c_imag + c_real * c_real);
        float amp_prev = sqrtf(p_imag * p_imag + p_real * p_real);
        energy += fabsf(amp_curr - amp_prev);
        pairs++;
    }

    return (pairs > 0) ? (energy / (float)pairs) : 0.0f;
}

void motion_detector_update(motion_detector_t *m) {
    if (m == NULL) {
        return;
    }

    m->energy      = motion_detector_compute_energy(m);
    m->energy_mean = filters_moving_avg_update(&m->energy_avg, m->energy);

    if (m->calib_count < MOTION_CALIB_PACKETS) {
        m->calib_count++;
        m->baseline_avg.alpha = 0.12f;
        m->baseline   = filters_exp_avg_update(&m->baseline_avg, m->energy_mean);
        m->state      = MOTION_STATE_CALIBRATING;
        m->motion     = false;
        m->confidence = 0.0f;
        return;
    }

    if (m->energy_mean >= m->threshold) {
        if (m->motion_events < m->min_events) {
            m->motion_events++;
        }
        if (m->motion_events >= m->min_events) {
            m->motion = true;
        }
    } else {
        if (m->motion_events > 0) {
            m->motion_events--;
        }
        if (m->motion_events < m->min_events) {
            m->motion = false;
        }
    }

    if (!m->motion) {
        m->baseline_avg.alpha = 0.02f;
        m->baseline = filters_exp_avg_update(&m->baseline_avg, m->energy_mean);
    }

    float span = fmaxf(m->threshold - m->baseline, 0.25f);
    float presence_thresh = m->baseline + span * 0.45f;

    if (m->motion) {
        m->state = MOTION_STATE_MOTION;
    } else if (m->energy_mean >= presence_thresh) {
        m->state = MOTION_STATE_PRESENCE;
    } else {
        m->state = MOTION_STATE_IDLE;
    }

    float norm = (m->energy_mean - m->baseline) / span;
    m->confidence = clampf(norm * 0.80f, 0.0f, 1.0f);
}

bool motion_detector_is_motion(const motion_detector_t *m) {
    if (m == NULL) {
        return false;
    }
    return m->motion;
}
