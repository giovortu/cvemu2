/* SN76489AN / SN76496 PSG emulation for CreatiVision / Dick Smith Wizzard.
 *
 * Original tone framework derived from MAME 0.53 (Nicola Salmoria);
 * noise generator updated to match verified TI SN76489AN silicon:
 *   - 15-bit Fibonacci LFSR, preset 0x4000 on register 6 writes
 *   - White noise: taps bit 0 ^ bit 1 -> bit 14 (maximal period 32,767)
 *   - Periodic noise: tap bit 0 -> bit 14 (15-step 1/15 duty pulse)
 *   - Free-running counters (no muted-channel Count fast-forward pop)
 *   - Full non-latch data byte handling for registers 1, 3, 5, 6, 7
 */

#include "sn76496.h"
#include <cstdio>

#define MAX_OUTPUT 0x7fff
#define STEP 0x10000

/* TI SN76489AN 15-bit noise shift register reset preset (bit 14 set) */
#define NG_PRESET 0x4000u

struct sn76496 sn[MAX_76496];

static void applyNoiseControl(struct sn76496 *R, int val)
{
  R->Register[6] = val & 0x07;
  R->NoiseFB = (R->Register[6] & 0x04) ? 1 : 0; /* 1 = white noise, 0 = periodic */
  int n = R->Register[6] & 0x03;
  /* Shift rate: clock/512, clock/1024, clock/2048, or Tone #2 output */
  R->Period[3] = (n == 3) ? (2 * R->Period[2]) : (int)(R->UpdateStep << (5 + n));
  if (R->Period[3] < 16)
    R->Period[3] = 16;
  if (R->Count[3] > R->Period[3])
    R->Count[3] = R->Period[3];

  /* Reset 15-bit noise LFSR to 0x4000 */
  R->RNG = NG_PRESET;
  R->Output[3] = (int)(R->RNG & 1u);
}

void sn76496Write(int chip, int data)
{
  struct sn76496 *R = &sn[chip];

  if (data & 0x80) {
    int r = (data & 0x70) >> 4;
    int c = r / 2;

    R->LastRegister = r;
    switch (r) {
    case 0:                    /* tone 0 : frequency */
    case 2:                    /* tone 1 : frequency */
    case 4:                    /* tone 2 : frequency */
      R->Register[r] = (R->Register[r] & 0x3f0) | (data & 0x0f);
      R->Period[c] = (int)(R->UpdateStep * R->Register[r]);
      if (R->Period[c] == 0) R->Period[c] = (int)R->UpdateStep;
      if (R->Count[c] > R->Period[c]) R->Count[c] = R->Period[c];
      if (r == 4 && (R->Register[6] & 0x03) == 0x03) {
        R->Period[3] = 2 * R->Period[2];
        if (R->Period[3] < 16) R->Period[3] = 16;
        if (R->Count[3] > R->Period[3]) R->Count[3] = R->Period[3];
      }
      break;
    case 1:                    /* tone 0 : volume */
    case 3:                    /* tone 1 : volume */
    case 5:                    /* tone 2 : volume */
    case 7:                    /* noise  : volume */
      R->Register[r] = data & 0x0f;
      R->Volume[c] = R->VolTable[data & 0x0f];
      break;
    case 6:                    /* noise  : frequency, mode */
      applyNoiseControl(R, data & 0x07);
      break;
    }
  } else {
    int r = R->LastRegister;
    int c = r / 2;

    switch (r) {
    case 0:                    /* tone 0 : frequency high 6 bits */
    case 2:                    /* tone 1 : frequency high 6 bits */
    case 4:                    /* tone 2 : frequency high 6 bits */
      R->Register[r] = (R->Register[r] & 0x0f) | ((data & 0x3f) << 4);
      R->Period[c] = (int)(R->UpdateStep * R->Register[r]);
      if (R->Period[c] == 0) R->Period[c] = (int)R->UpdateStep;
      if (R->Count[c] > R->Period[c]) R->Count[c] = R->Period[c];
      if (r == 4 && (R->Register[6] & 0x03) == 0x03) {
        R->Period[3] = 2 * R->Period[2];
        if (R->Period[3] < 16) R->Period[3] = 16;
        if (R->Count[3] > R->Period[3]) R->Count[3] = R->Period[3];
      }
      break;
    case 1:                    /* tone 0 : volume */
    case 3:                    /* tone 1 : volume */
    case 5:                    /* tone 2 : volume */
    case 7:                    /* noise  : volume */
      R->Register[r] = data & 0x0f;
      R->Volume[c] = R->VolTable[data & 0x0f];
      break;
    case 6:                    /* noise  : frequency, mode */
      applyNoiseControl(R, data & 0x07);
      break;
    }
  }
}

void sn76496Update(int chip, int16_t *buffer, int length)
{
  int i;
  struct sn76496 *R = &sn[chip];

  if (R->Period[3] < 16)
    R->Period[3] = 16;

  while (length > 0) {
    int vol[4];
    int left;

    /* vol[] keeps track of how long each waveform stays at logic 1 during the sample. */
    vol[0] = vol[1] = vol[2] = vol[3] = 0;

    for (i = 0; i < 3; i++) {
      if (R->Output[i])
        vol[i] += R->Count[i];
      R->Count[i] -= STEP;

      while (R->Count[i] <= 0) {
        R->Count[i] += R->Period[i];
        if (R->Count[i] > 0) {
          R->Output[i] ^= 1;
          if (R->Output[i])
            vol[i] += R->Period[i];
          break;
        }
        R->Count[i] += R->Period[i];
        vol[i] += R->Period[i];
      }
      if (R->Output[i])
        vol[i] -= R->Count[i];
    }

    left = STEP;
    do {
      int nextevent = (R->Count[3] < left) ? R->Count[3] : left;

      if (R->Output[3])
        vol[3] += R->Count[3];
      R->Count[3] -= nextevent;
      if (R->Count[3] <= 0) {
        /* TI SN76489AN 15-bit Fibonacci LFSR:
         * White noise:    bit14 = bit0 ^ bit1 (period 32,767)
         * Periodic noise: bit14 = bit0        (period 15) */
        unsigned int fb = R->NoiseFB
                              ? ((R->RNG & 1u) ^ ((R->RNG >> 1) & 1u))
                              : (R->RNG & 1u);
        R->RNG = (R->RNG >> 1) | (fb << 14);
        if (R->RNG == 0)
          R->RNG = NG_PRESET;
        R->Output[3] = (int)(R->RNG & 1u);

        R->Count[3] += R->Period[3];
        if (R->Output[3])
          vol[3] += R->Period[3];
      }
      if (R->Output[3])
        vol[3] -= R->Count[3];
      left -= nextevent;
    } while (left > 0);

    int64_t out_val = (int64_t)(2 * vol[0] - STEP) * R->Volume[0] +
                      (int64_t)(2 * vol[1] - STEP) * R->Volume[1] +
                      (int64_t)(2 * vol[2] - STEP) * R->Volume[2] +
                      (int64_t)(2 * vol[3] - STEP) * R->Volume[3];
    *(buffer++) = (int16_t)(out_val / STEP);
    length--;
  }
}

static void sn76496_set_clock(int chip, int clock)
{
  struct sn76496 *R = &sn[chip];
  R->UpdateStep = (unsigned int)(((double)STEP * R->SampleRate * 16.0) / clock);
}

static void sn76496_set_gain(int chip, int gain)
{
  (void)gain;
  struct sn76496 *R = &sn[chip];
  int i;
  double out;

  /* Base output is MAX_OUTPUT / 4 to prevent clipping when all 4 channels are active. */
  out = MAX_OUTPUT / 4.0;
  /* build volume table (2dB per step) */
  for (i = 0; i < 15; i++) {
    R->VolTable[i] = (int)out;
    out /= 1.258925412;         /* = 10 ^ (2/20) = 2dB */
  }
  R->VolTable[15] = 0;
}

int sn76496Init(int chip, int clock, int gain, int sample_rate)
{
  int i;
  struct sn76496 *R = &sn[chip];

  R->SampleRate = sample_rate;
  sn76496_set_clock(chip, clock);

  for (i = 0; i < 4; i++)
    R->Volume[i] = 0;

  R->LastRegister = 0;
  for (i = 0; i < 8; i += 2) {
    R->Register[i] = 0;
    R->Register[i + 1] = 0x0f;  /* volume = 15 (muted) */
  }

  for (i = 0; i < 3; i++) {
    R->Output[i] = 0;
    R->Period[i] = R->Count[i] = (int)R->UpdateStep;
  }

  R->NoiseFB = 0;
  R->Period[3] = (int)(R->UpdateStep << 5);
  if (R->Period[3] < 16)
    R->Period[3] = 16;
  R->Count[3] = R->Period[3];
  R->RNG = NG_PRESET;
  R->Output[3] = (int)(R->RNG & 1u);

  sn76496_set_gain(chip, gain & 0xff);

  return 0;
}
