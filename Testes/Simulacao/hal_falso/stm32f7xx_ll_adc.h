#pragma once
/* O ADC1 nao e simulado: estas macros so precisam compilar. */
static const uint16_t fakeVrefintCal = 1500u;
#define VREFINT_CAL_ADDR (&fakeVrefintCal)
#define VREFINT_CAL_VREF 3300u
#define __LL_ADC_CALC_VREFANALOG_VOLTAGE(raw, resolution) (3300u + 0u * (raw))
#define __LL_ADC_CALC_TEMPERATURE(vdda, raw, resolution) (25 + 0 * (int)(raw))
