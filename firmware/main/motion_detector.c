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

void motion_detector_recalibrate(motion_detector_t *m) {
    if (m == NULL) {
        return;
    }
    m->calib_count      = 0;
    m->motion           = false;
    m->motion_events    = 0;
    m->state            = MOTION_STATE_CALIBRATING;
    m->confidence       = 0.0f;
    m->energy           = 0.0f;
    m->energy_mean      = 0.0f;
    m->baseline         = 0.0f;
    m->ref_initialized  = false;
    memset(m->ref_norm, 0, sizeof(m->ref_norm));
    m->csi.has_previous = false;
    filters_moving_avg_init(&m->energy_avg, m->window);
    filters_exp_avg_init(&m->baseline_avg, 0.10f);
}

void motion_detector_set_threshold(motion_detector_t *m, float threshold) {
    if (m == NULL) {
        return;
    }
    m->threshold = clampf(threshold, MOTION_THRESHOLD_MIN, MOTION_THRESHOLD_MAX);
}

static void extract_subcarriers(motion_detector_t *m) {
    size_t pairs = m->csi.length / 2;
    if (pairs > CSI_SUBCARRIER_MAX / 2) {
        pairs = CSI_SUBCARRIER_MAX / 2;
    }
    if (pairs == 0) {
        memset(m->subcarriers, 0, sizeof(m->subcarriers));
        return;
    }

    float sum_amp = 0.0f;
    size_t valid_count = 0;
    for (size_t i = 0; i < pairs; i++) {
        float imag = (float)m->csi.current[i * 2];
        float real = (float)m->csi.current[i * 2 + 1];
        float amp = sqrtf(imag * imag + real * real);
        if (amp > 1.0f) {
            sum_amp += amp;
            valid_count++;
        }
    }

    if (valid_count == 0) {
        memset(m->subcarriers, 0, sizeof(m->subcarriers));
        return;
    }
    float mean_amp = sum_amp / (float)valid_count;
    if (mean_amp < 1.0f) {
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
        float amp = sqrtf(imag * imag + real * real);
        m->subcarriers[k] = (amp > 1.0f) ? ((amp / mean_amp) * 15.0f) : 0.0f;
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

    size_t pairs = m->csi.length / 2;
    if (pairs > CSI_SUBCARRIER_MAX / 2) {
        pairs = CSI_SUBCARRIER_MAX / 2;
    }

    float amp_curr[CSI_SUBCARRIER_MAX / 2];
    float amp_prev[CSI_SUBCARRIER_MAX / 2];
    float sum_curr = 0.0f;
    float sum_prev = 0.0f;
    size_t valid_count = 0;

    for (size_t k = 0; k < pairs; k++) {
        float c_imag = (float)m->csi.current[k * 2];
        float c_real = (float)m->csi.current[k * 2 + 1];
        float p_imag = (float)m->csi.previous[k * 2];
        float p_real = (float)m->csi.previous[k * 2 + 1];

        amp_curr[k] = sqrtf(c_imag * c_imag + c_real * c_real);
        amp_prev[k] = sqrtf(p_imag * p_imag + p_real * p_real);

        if (amp_curr[k] > 1.0f && amp_prev[k] > 1.0f) {
            sum_curr += amp_curr[k];
            sum_prev += amp_prev[k];
            valid_count++;
        }
    }

    if (valid_count == 0) {
        return 0.0f;
    }

    float mean_curr = sum_curr / (float)valid_count;
    float mean_prev = sum_prev / (float)valid_count;
    if (mean_curr < 1.0f || mean_prev < 1.0f) {
        return 0.0f;
    }

    float dyn_sum = 0.0f;
    for (size_t k = 0; k < pairs; k++) {
        if (amp_curr[k] > 1.0f && amp_prev[k] > 1.0f) {
            float nc = amp_curr[k] / mean_curr;
            float np = amp_prev[k] / mean_prev;
            dyn_sum += fabsf(nc - np);
        }
    }
    float dyn_energy = 10.0f * (dyn_sum / (float)valid_count);

    float static_dev = 0.0f;
    if (!m->ref_initialized) {
        memset(m->ref_norm, 0, sizeof(m->ref_norm));
        for (size_t k = 0; k < pairs; k++) {
            if (amp_curr[k] > 1.0f && amp_prev[k] > 1.0f) {
                m->ref_norm[k] = amp_curr[k] / mean_curr;
            }
        }
        m->ref_initialized = true;
    } else {
        float static_sum = 0.0f;
        size_t ref_count = 0;
        for (size_t k = 0; k < pairs; k++) {
            if (amp_curr[k] > 1.0f && amp_prev[k] > 1.0f && m->ref_norm[k] > 0.05f) {
                float nc = amp_curr[k] / mean_curr;
                static_sum += fabsf(nc - m->ref_norm[k]);
                ref_count++;
            }
        }
        if (ref_count > 0) {
            static_dev = 10.0f * (static_sum / (float)ref_count);
        }

        float alpha = 0.0f;
        if (m->calib_count < MOTION_CALIB_PACKETS) {
            alpha = 0.12f;
        } else if (m->state == MOTION_STATE_IDLE) {
            alpha = 0.004f;
        }

        if (alpha > 0.0f) {
            for (size_t k = 0; k < pairs; k++) {
                if (amp_curr[k] > 1.0f && amp_prev[k] > 1.0f) {
                    float nc = amp_curr[k] / mean_curr;
                    if (m->ref_norm[k] > 0.05f) {
                        m->ref_norm[k] = (1.0f - alpha) * m->ref_norm[k] + alpha * nc;
                    } else {
                        m->ref_norm[k] = nc;
                    }
                }
            }
        }
    }

    return 0.70f * dyn_energy + 0.30f * static_dev;
}

void motion_detector_update(motion_detector_t *m) {
    if (m == NULL) {
        return;
    }

    m->energy      = motion_detector_compute_energy(m);
    m->energy_mean = filters_moving_avg_update(&m->energy_avg, m->energy);

    if (m->calib_count < MOTION_CALIB_PACKETS) {
        m->calib_count++;
        m->baseline_avg.alpha = 0.10f;
        m->baseline   = filters_exp_avg_update(&m->baseline_avg, m->energy_mean);
        m->state      = MOTION_STATE_CALIBRATING;
        m->motion     = false;
        m->confidence = 0.0f;
        return;
    }

    float excess = fmaxf(0.0f, m->energy_mean - m->baseline);

    if (excess >= m->threshold) {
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

    if (!m->motion && excess < m->threshold * 0.42f) {
        m->baseline_avg.alpha = 0.01f;
        m->baseline = filters_exp_avg_update(&m->baseline_avg, m->energy_mean);
    }

    if (m->motion) {
        m->state = MOTION_STATE_MOTION;
    } else if (excess >= m->threshold * 0.42f) {
        m->state = MOTION_STATE_PRESENCE;
    } else {
        m->state = MOTION_STATE_IDLE;
    }

    float norm = excess / fmaxf(m->threshold * 1.60f, 0.25f);
    m->confidence = clampf(norm, 0.0f, 1.0f);
}

bool motion_detector_is_motion(const motion_detector_t *m) {
    if (m == NULL) {
        return false;
    }
    return m->motion;
}
