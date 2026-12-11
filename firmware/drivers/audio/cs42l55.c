/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
 * $Id: wm8975.c 28572 2010-11-13 11:38:38Z theseven $
 *
 * Driver for Cirrus Logic CS42L55 audio codec
 *
 * Copyright (c) 2010 Michael Sparmann
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This software is distributed on an "AS IS" basis, WITHOUT WARRANTY OF ANY
 * KIND, either express or implied.
 *
 ****************************************************************************/

#include "logf.h"
#include "system.h"
#include "kernel.h"
#include "string.h"
#include "audio.h"
#include "sound.h"
#include "audiohw.h"
#include "cscodec.h"
#include "cs42l55.h"

static int bass, treble;
static int active_dsp_modules;  /* powered DSP modules mask */
#ifdef HAVE_PCM_CODEC_IDLE
static struct mutex codec_power_mutex;
static struct mutex codec_rmw_mutex;
static volatile bool codec_idle;
static bool headphone_power_requested;
static bool lineout_power_requested;
static unsigned char headphone_volume_a;
static unsigned char headphone_volume_b;
static unsigned char lineout_volume_a;
static unsigned char lineout_volume_b;
static int prescaler_value;
static bool prescaler_valid;

#define ANALOG_MAX_ATTENUATION 0x40
#endif

/* convert tenth of dB volume (-600..120) to volume register value */
static int vol_tenthdb2hw(int db)
{
    /* -60dB to +12dB in 1dB steps */
    /* 0001100 == +12dB (0xc) */
    /* 0000000 == 0dB   (0x0) */
    /* 1000100 == -60dB (0x44, this is actually -58dB) */
    if (db <= -600) return HPACTL_HPAMUTE;
    return (db / 10) & HPACTL_HPAVOL_MASK;
}

static void cscodec_setbits(int reg, unsigned char off, unsigned char on)
{
#ifdef HAVE_PCM_CODEC_IDLE
    mutex_lock(&codec_rmw_mutex);
#endif
    unsigned char data = (cscodec_read(reg) & ~off) | on;
    cscodec_write(reg, data);
#ifdef HAVE_PCM_CODEC_IDLE
    mutex_unlock(&codec_rmw_mutex);
#endif
}

static void audiohw_mute(bool mute)
{
    if (mute) cscodec_setbits(PLAYCTL, 0, PLAYCTL_MSTAMUTE | PLAYCTL_MSTBMUTE);
    else cscodec_setbits(PLAYCTL, PLAYCTL_MSTAMUTE | PLAYCTL_MSTBMUTE, 0);
}

#ifdef HAVE_PCM_CODEC_IDLE
static void audiohw_apply_output_power(void)
{
    unsigned char power = PWRCTL2_PDN_HPA_ALWAYS |
                          PWRCTL2_PDN_HPB_ALWAYS |
                          PWRCTL2_PDN_LINA_ALWAYS |
                          PWRCTL2_PDN_LINB_ALWAYS;

    if (headphone_power_requested)
    {
        power &= ~(PWRCTL2_PDN_HPA_MASK | PWRCTL2_PDN_HPB_MASK);
        power |= PWRCTL2_PDN_HPA_NEVER | PWRCTL2_PDN_HPB_NEVER;
    }

    if (lineout_power_requested)
    {
        power &= ~(PWRCTL2_PDN_LINA_MASK | PWRCTL2_PDN_LINB_MASK);
        power |= PWRCTL2_PDN_LINA_NEVER | PWRCTL2_PDN_LINB_NEVER;
    }

    cscodec_write(PWRCTL2, power);
}
#endif

void audiohw_preinit(void)
{
#ifdef HAVE_PCM_CODEC_IDLE
    mutex_init(&codec_power_mutex);
    mutex_init(&codec_rmw_mutex);
#endif

    cscodec_power(true);
    cscodec_clock(true);
    cscodec_reset(true);
    sleep(HZ / 100);
    cscodec_reset(false);

    bass = 0;
    treble = 0;
    active_dsp_modules = 0;
#ifdef HAVE_PCM_CODEC_IDLE
    codec_idle = false;
    headphone_power_requested = true;
    lineout_power_requested = false;
    headphone_volume_a = HPACTL_HPAMUTE;
    headphone_volume_b = HPBCTL_HPBMUTE;
    lineout_volume_a = LINEACTL_LINEAMUTE;
    lineout_volume_b = LINEBCTL_LINEBMUTE;
    prescaler_valid = false;
#endif

    /* Ask Cirrus or maybe Apple what the hell this means */
    cscodec_write(HIDDENCTL, HIDDENCTL_UNLOCK);
    cscodec_write(HIDDEN2E, HIDDEN2E_DEFAULT);
    cscodec_write(HIDDEN32, HIDDEN32_DEFAULT);
    cscodec_write(HIDDEN33, HIDDEN33_DEFAULT);
    cscodec_write(HIDDEN34, HIDDEN34_DEFAULT);
    cscodec_write(HIDDEN35, HIDDEN35_DEFAULT);
    cscodec_write(HIDDEN36, HIDDEN36_DEFAULT);
    cscodec_write(HIDDEN37, HIDDEN37_DEFAULT);
    cscodec_write(HIDDEN3A, HIDDEN3A_DEFAULT);
    cscodec_write(HIDDEN3C, HIDDEN3C_DEFAULT);
    cscodec_write(HIDDEN3D, HIDDEN3D_DEFAULT);
    cscodec_write(HIDDEN3E, HIDDEN3E_DEFAULT);
    cscodec_write(HIDDEN3F, HIDDEN3F_DEFAULT);
    cscodec_write(HIDDENCTL, HIDDENCTL_LOCK);

    cscodec_write(PWRCTL2, PWRCTL2_PDN_LINA_ALWAYS | PWRCTL2_PDN_LINB_ALWAYS
                         | PWRCTL2_PDN_HPA_NEVER | PWRCTL2_PDN_HPB_NEVER);
    cscodec_write(CLKCTL1, CLKCTL1_MASTER | CLKCTL1_SCLKMCLK_BEFORE
                         | CLKCTL1_MCLKDIV2);
    cscodec_write(CLKCTL2, CLKCTL2_44100HZ);
    cscodec_write(MISCCTL, MISCCTL_UNDOC4 | MISCCTL_ANLGZC | MISCCTL_DIGSFT);
    cscodec_write(PWRCTL1, PWRCTL1_PDN_CHRG | PWRCTL1_PDN_ADCA
                         | PWRCTL1_PDN_ADCB | PWRCTL1_PDN_CODEC);
    cscodec_write(PLAYCTL, PLAYCTL_PDN_DSP
                         | PLAYCTL_MSTAMUTE | PLAYCTL_MSTBMUTE);
    cscodec_write(PGAACTL, 0);
    cscodec_write(PGABCTL, 0);
    cscodec_write(HPACTL, HPACTL_HPAMUTE);
    cscodec_write(HPBCTL, HPBCTL_HPBMUTE);
    cscodec_write(LINEACTL, LINEACTL_LINEAMUTE);
    cscodec_write(LINEBCTL, LINEBCTL_LINEBMUTE);
    cscodec_write(PWRCTL1, PWRCTL1_PDN_CHRG | PWRCTL1_PDN_ADCA
                         | PWRCTL1_PDN_ADCB);
}

void audiohw_postinit(void)
{
#ifdef HAVE_PCM_CODEC_IDLE
    headphone_volume_a = 0;
    headphone_volume_b = 0;
    lineout_volume_a = 0;
    lineout_volume_b = 0;
#endif
    cscodec_write(HPACTL, 0);
    cscodec_write(HPBCTL, 0);
    cscodec_write(LINEACTL, 0);
    cscodec_write(LINEBCTL, 0);
    cscodec_write(CLSHCTL, CLSHCTL_ADPTPWR_SIGNAL);
    audiohw_mute(false);
#ifdef HAVE_PCM_CODEC_IDLE
    codec_idle = false;
#endif
}

void audiohw_set_volume(int vol_l, int vol_r)
{
    vol_l = vol_tenthdb2hw(vol_l);
    vol_r = vol_tenthdb2hw(vol_r);
#ifdef HAVE_PCM_CODEC_IDLE
    mutex_lock(&codec_power_mutex);
    /* The UI steps volume in 0.2dB increments but the
     * codec register moves in 1dB steps, so most calls
     * during a wheel spin land on the value already in
     * the hardware. Skip those I2C writes, and skip
     * writes to a powered-down output entirely; the
     * cached value is applied when the output is
     * enabled or the codec wakes. */
    if (!codec_idle && headphone_power_requested &&
        (headphone_volume_a !=
             (unsigned char)(vol_l << HPACTL_HPAVOL_SHIFT) ||
         headphone_volume_b !=
             (unsigned char)(vol_r << HPBCTL_HPBVOL_SHIFT)))
    {
        cscodec_write(HPACTL,
                      vol_l << HPACTL_HPAVOL_SHIFT);
        cscodec_write(HPBCTL,
                      vol_r << HPBCTL_HPBVOL_SHIFT);
    }
    headphone_volume_a = vol_l << HPACTL_HPAVOL_SHIFT;
    headphone_volume_b = vol_r << HPBCTL_HPBVOL_SHIFT;
    mutex_unlock(&codec_power_mutex);
#else
    cscodec_setbits(HPACTL, HPACTL_HPAVOL_MASK | HPACTL_HPAMUTE,
                    vol_l << HPACTL_HPAVOL_SHIFT);
    cscodec_setbits(HPBCTL, HPBCTL_HPBVOL_MASK | HPBCTL_HPBMUTE,
                    vol_r << HPBCTL_HPBVOL_SHIFT);
#endif
}

void audiohw_set_lineout_volume(int vol_l, int vol_r)
{
    vol_l = vol_tenthdb2hw(vol_l);
    vol_r = vol_tenthdb2hw(vol_r);
#ifdef HAVE_PCM_CODEC_IDLE
    mutex_lock(&codec_power_mutex);
    /* Lineout is usually unconnected (dock only); do
     * not spend two I2C writes per volume step on a
     * powered-down output. The cached value is written
     * by audiohw_enable_lineout() when it connects. */
    if (!codec_idle && lineout_power_requested &&
        (lineout_volume_a !=
             (unsigned char)(vol_l <<
                             LINEACTL_LINEAVOL_SHIFT) ||
         lineout_volume_b !=
             (unsigned char)(vol_r <<
                             LINEBCTL_LINEBVOL_SHIFT)))
    {
        cscodec_write(LINEACTL,
                      vol_l << LINEACTL_LINEAVOL_SHIFT);
        cscodec_write(LINEBCTL,
                      vol_r << LINEBCTL_LINEBVOL_SHIFT);
    }
    lineout_volume_a = vol_l << LINEACTL_LINEAVOL_SHIFT;
    lineout_volume_b = vol_r << LINEBCTL_LINEBVOL_SHIFT;
    mutex_unlock(&codec_power_mutex);
#else
    cscodec_setbits(LINEACTL, LINEACTL_LINEAVOL_MASK | LINEACTL_LINEAMUTE,
                    vol_l << LINEACTL_LINEAVOL_SHIFT);
    cscodec_setbits(LINEBCTL, LINEBCTL_LINEBVOL_MASK | LINEBCTL_LINEBMUTE,
                    vol_r << LINEBCTL_LINEBVOL_SHIFT);
#endif
}

void audiohw_enable_lineout(bool enable)
{
#ifdef HAVE_PCM_CODEC_IDLE
    mutex_lock(&codec_power_mutex);
    lineout_power_requested = enable;
    audiohw_apply_output_power();
    if (enable && !codec_idle)
    {
        /* Volume writes were skipped while disconnected. */
        cscodec_write(LINEACTL, lineout_volume_a);
        cscodec_write(LINEBCTL, lineout_volume_b);
    }
    mutex_unlock(&codec_power_mutex);
#else
    if (enable)
        cscodec_setbits(PWRCTL2, PWRCTL2_PDN_LINA_MASK | PWRCTL2_PDN_LINB_MASK,
                        PWRCTL2_PDN_LINA_NEVER | PWRCTL2_PDN_LINB_NEVER);
    else
        cscodec_setbits(PWRCTL2, PWRCTL2_PDN_LINA_MASK | PWRCTL2_PDN_LINB_MASK,
                        PWRCTL2_PDN_LINA_ALWAYS | PWRCTL2_PDN_LINB_ALWAYS);
#endif
}

void audiohw_set_hp_power(bool enable)
{
#ifdef HAVE_PCM_CODEC_IDLE
    mutex_lock(&codec_power_mutex);
    headphone_power_requested = enable;
    audiohw_apply_output_power();
    if (enable && !codec_idle)
    {
        cscodec_write(HPACTL, headphone_volume_a);
        cscodec_write(HPBCTL, headphone_volume_b);
    }
    mutex_unlock(&codec_power_mutex);
#else
    if (enable)
        cscodec_setbits(PWRCTL2, PWRCTL2_PDN_HPA_MASK | PWRCTL2_PDN_HPB_MASK,
                        PWRCTL2_PDN_HPA_NEVER | PWRCTL2_PDN_HPB_NEVER);
    else
        cscodec_setbits(PWRCTL2, PWRCTL2_PDN_HPA_MASK | PWRCTL2_PDN_HPB_MASK,
                        PWRCTL2_PDN_HPA_ALWAYS | PWRCTL2_PDN_HPB_ALWAYS);
#endif
}

void audiohw_idle_powerdown(void)
{
#ifdef HAVE_PCM_CODEC_IDLE
    mutex_lock(&codec_power_mutex);

    if (codec_idle)
    {
        mutex_unlock(&codec_power_mutex);
        return;
    }

    /* Publish idle first so volume changes racing this sequence are cached
     * for the next wake rather than undoing the analog mute. */
    codec_idle = true;
    audiohw_mute(true);
    cscodec_write(HPACTL,
                  HPACTL_HPAMUTE | ANALOG_MAX_ATTENUATION);
    cscodec_write(HPBCTL,
                  HPBCTL_HPBMUTE | ANALOG_MAX_ATTENUATION);
    cscodec_write(LINEACTL,
                  LINEACTL_LINEAMUTE | ANALOG_MAX_ATTENUATION);
    cscodec_write(LINEBCTL,
                  LINEBCTL_LINEBMUTE | ANALOG_MAX_ATTENUATION);
    cscodec_write(PWRCTL1, PWRCTL1_PDN_CHRG | PWRCTL1_PDN_ADCA
                         | PWRCTL1_PDN_ADCB | PWRCTL1_PDN_CODEC);
    /* The datasheet only permits MCLKDIS while PDN_CODEC is set. */
    cscodec_setbits(CLKCTL1, 0, CLKCTL1_MCLKDIS);

    mutex_unlock(&codec_power_mutex);
#else
    audiohw_mute(true);
    /* Master mute prevents pop; CS42L55 preserves register values during
     * PDN_CODEC. */
    cscodec_write(PWRCTL1, PWRCTL1_PDN_CHRG | PWRCTL1_PDN_ADCA
                         | PWRCTL1_PDN_ADCB | PWRCTL1_PDN_CODEC);
#endif
}

void audiohw_idle_powerup(void)
{
#ifdef HAVE_PCM_CODEC_IDLE
    mutex_lock(&codec_power_mutex);

    if (!codec_idle)
    {
        mutex_unlock(&codec_power_mutex);
        return;
    }

    /* The target enables the external MCLK before entering here. */
    cscodec_setbits(CLKCTL1, CLKCTL1_MCLKDIS, 0);
    cscodec_write(PWRCTL1, PWRCTL1_PDN_CHRG | PWRCTL1_PDN_ADCA
                         | PWRCTL1_PDN_ADCB);
    /* DS773F1 section 4.11 requires 75 ms after clearing PDN_CODEC
     * before the headphone or line amplifiers may be unmuted. Complete the
     * interval even if both are currently disabled so a concurrent output
     * enable cannot expose an incompletely stabilized codec. */
    sleep((75 * HZ + 999) / 1000);
    cscodec_write(HPACTL, headphone_volume_a);
    cscodec_write(HPBCTL, headphone_volume_b);
    cscodec_write(LINEACTL, lineout_volume_a);
    cscodec_write(LINEBCTL, lineout_volume_b);
    audiohw_mute(false);
    codec_idle = false;

    mutex_unlock(&codec_power_mutex);
#else
    /* Clear PDN_CODEC; registers are maintained during power-down. */
    cscodec_write(PWRCTL1, PWRCTL1_PDN_CHRG | PWRCTL1_PDN_ADCA
                         | PWRCTL1_PDN_ADCB);
    udelay(200);
    audiohw_mute(false);
#endif
}

static void handle_dsp_power(int dsp_module, bool onoff)
{
    if (onoff)
    {
        if (!active_dsp_modules)
            cscodec_setbits(PLAYCTL, PLAYCTL_PDN_DSP, 0);
        active_dsp_modules |= dsp_module;
    }
    else
    {
        active_dsp_modules &= ~dsp_module;
        if (!active_dsp_modules)
            cscodec_setbits(PLAYCTL, 0, PLAYCTL_PDN_DSP);
    }
}

static void handle_tone_onoff(void)
{
    if (bass || treble)
    {
        handle_dsp_power(DSP_MODULE_TONE, 1);
        cscodec_setbits(BTCTL, 0, BTCTL_TCEN);
    }
    else
    {
        cscodec_setbits(BTCTL, BTCTL_TCEN, 0);
        handle_dsp_power(DSP_MODULE_TONE, 0);
    }
}

void audiohw_set_bass(int value)
{
    bass = value;
    handle_tone_onoff();
    if (value >= -105 && value <= 120)
        cscodec_setbits(TONECTL, TONECTL_BASS_MASK,
                        (8 - value / 15) << TONECTL_BASS_SHIFT);
}

void audiohw_set_treble(int value)
{
    treble = value;
    handle_tone_onoff();
    if (value >= -105 && value <= 120)
        cscodec_setbits(TONECTL, TONECTL_TREB_MASK,
                        (8 - value / 15) << TONECTL_TREB_SHIFT);
}

void audiohw_set_bass_cutoff(int value)
{
    cscodec_setbits(BTCTL, BTCTL_BASSCF_MASK,
                    (value - 1) << BTCTL_BASSCF_SHIFT);
}

void audiohw_set_treble_cutoff(int value)
{
    cscodec_setbits(BTCTL, BTCTL_TREBCF_MASK,
                    (value - 1) << BTCTL_TREBCF_SHIFT);
}

void audiohw_set_prescaler(int value)
{
#ifdef HAVE_PCM_CODEC_IDLE
    /* Called on every volume step, but the prescale
     * only changes with tone/EQ boost; each setbits is
     * a read plus a write on the shared I2C bus. */
    if (prescaler_valid && prescaler_value == value)
        return;
    prescaler_value = value;
    prescaler_valid = true;
#endif
    cscodec_setbits(MSTAVOL, MSTAVOL_VOLUME_MASK,
                    (-value / 5) << MSTAVOL_VOLUME_SHIFT);
    cscodec_setbits(MSTBVOL, MSTBVOL_VOLUME_MASK,
                    (-value / 5) << MSTBVOL_VOLUME_SHIFT);
}

/* Nice shutdown of CS42L55 codec */
void audiohw_close(void)
{
#ifdef HAVE_PCM_CODEC_IDLE
    mutex_lock(&codec_power_mutex);

    codec_idle = true;
#endif
    audiohw_mute(true);
#ifdef HAVE_PCM_CODEC_IDLE
    cscodec_write(HPACTL,
                  HPACTL_HPAMUTE | ANALOG_MAX_ATTENUATION);
    cscodec_write(HPBCTL,
                  HPBCTL_HPBMUTE | ANALOG_MAX_ATTENUATION);
    cscodec_write(LINEACTL,
                  LINEACTL_LINEAMUTE | ANALOG_MAX_ATTENUATION);
    cscodec_write(LINEBCTL,
                  LINEBCTL_LINEBMUTE | ANALOG_MAX_ATTENUATION);
#else
    cscodec_write(HPACTL, HPACTL_HPAMUTE);
    cscodec_write(HPBCTL, HPBCTL_HPBMUTE);
    cscodec_write(LINEACTL, LINEACTL_LINEAMUTE);
    cscodec_write(LINEBCTL, LINEBCTL_LINEBMUTE);
#endif
    cscodec_write(PWRCTL1, PWRCTL1_PDN_CHRG | PWRCTL1_PDN_ADCA
                         | PWRCTL1_PDN_ADCB | PWRCTL1_PDN_CODEC);
    cscodec_reset(true);
    cscodec_clock(false);
    cscodec_power(false);

#ifdef HAVE_PCM_CODEC_IDLE
    mutex_unlock(&codec_power_mutex);
#endif
}

/* Note: Disable output before calling this function */
void audiohw_set_frequency(int fsel)
{
    if (fsel == HW_FREQ_8) cscodec_write(CLKCTL2, CLKCTL2_8000HZ);
    else if (fsel == HW_FREQ_11) cscodec_write(CLKCTL2, CLKCTL2_11025HZ);
    else if (fsel == HW_FREQ_12) cscodec_write(CLKCTL2, CLKCTL2_12000HZ);
    else if (fsel == HW_FREQ_16) cscodec_write(CLKCTL2, CLKCTL2_16000HZ);
    else if (fsel == HW_FREQ_22) cscodec_write(CLKCTL2, CLKCTL2_22050HZ);
    else if (fsel == HW_FREQ_24) cscodec_write(CLKCTL2, CLKCTL2_24000HZ);
    else if (fsel == HW_FREQ_32) cscodec_write(CLKCTL2, CLKCTL2_32000HZ);
    else if (fsel == HW_FREQ_44) cscodec_write(CLKCTL2, CLKCTL2_44100HZ);
    else if (fsel == HW_FREQ_48) cscodec_write(CLKCTL2, CLKCTL2_48000HZ);
}

#ifdef HAVE_RECORDING
/* Saves power for targets supporting only mono microphone. */
#define MONO_MIC

/* Classic OF does not bypass PGA when line-in is selected. It can be
 * bypassed for power saving instead of using it at fixed 0 dB gain.
 * See CS42L55 DS, Figure 1 (Typical Connection Diagram), Note 4.
 */
/*#define BYPASS_PGA*/

void audiohw_enable_recording(bool source_mic)
{
#ifdef HAVE_PCM_CODEC_IDLE
    mutex_lock(&codec_power_mutex);
#endif

    /* mute ADCs */
    cscodec_write(ADCCTL, ADCCTL_ADCAMUTE | ADCCTL_ADCBMUTE);

    /* from cs42l55 DS:
     *  PWRCTL1[3]: ADC charge pump, for optimal ADC performance
     *  and power consumption, set to ‘1’b when VA > 2.1 V and
     *  set to ‘0’b when VA < 2.1 V.
     */
    if (source_mic)
    {
        #ifdef MONO_MIC
        /* power-up CODEC, ADCA and ADC pump */
        cscodec_write(PWRCTL1, PWRCTL1_PDN_ADCB);
        #else
        /* power-up CODEC, ADCA, ADCB and ADC pump */
        cscodec_write(PWRCTL1, 0);
        #endif

        #ifdef BYPASS_PGA
        /* select PGA as input */
        cscodec_setbits(ALHMUX, ALHMUX_ADCAMUX_MASK | ALHMUX_ADCBMUX_MASK,
                            ALHMUX_ADCAMUX_PGAA | ALHMUX_ADCBMUX_PGAB);
        #endif

        /* configure PGA: select AIN2 and set gain */
        cscodec_write(PGAACTL, PGAACTL_MUX_AIN2A |
                            ((PGA_GAIN_DB << 1) & PGAACTL_VOLUME_MASK));
        #ifndef MONO_MIC
        cscodec_write(PGABCTL, PGABCTL_MUX_AIN2B |
                            ((PGA_GAIN_DB << 1) & PGABCTL_VOLUME_MASK));
        #endif
    }
    else /* line-in */
    {
        /* power-up CODEC, ADCA, ADCB and ADC pump */
        cscodec_write(PWRCTL1, 0);

        #ifdef BYPASS_PGA
        /* selects AIN1 as input (PGA is bypassed) */
        cscodec_setbits(ALHMUX, ALHMUX_ADCAMUX_MASK | ALHMUX_ADCBMUX_MASK,
                            ALHMUX_ADCAMUX_AIN1A | ALHMUX_ADCBMUX_AIN1B);
        #else
        /* configure PGA: select AIN1 and set gain to 0dB */
        cscodec_write(PGAACTL, PGAACTL_MUX_AIN1A);
        cscodec_write(PGABCTL, PGABCTL_MUX_AIN1B);
        #endif
    }

    cscodec_write(ADCCTL, 0);   /* unmute ADCs */

#ifdef HAVE_PCM_CODEC_IDLE
    mutex_unlock(&codec_power_mutex);
#endif
}

void audiohw_disable_recording(void)
{
#ifdef HAVE_PCM_CODEC_IDLE
    mutex_lock(&codec_power_mutex);
#endif

    /* reset used registers to default values */
    cscodec_write(PGAACTL, 0);
    cscodec_write(PGABCTL, 0);
#ifdef BYPASS_PGA
    cscodec_setbits(ALHMUX, ALHMUX_ADCAMUX_MASK | ALHMUX_ADCBMUX_MASK,
                        ALHMUX_ADCAMUX_PGAA | ALHMUX_ADCBMUX_PGAB);
#endif
#ifdef HAVE_PCM_CODEC_IDLE
    /* Power down the ADC section without changing PDN_CODEC. Recording can
     * close concurrently with the deferred idle transition. */
    cscodec_setbits(PWRCTL1,
                    PWRCTL1_PDN_CHRG | PWRCTL1_PDN_ADCA | PWRCTL1_PDN_ADCB,
                    PWRCTL1_PDN_CHRG | PWRCTL1_PDN_ADCA | PWRCTL1_PDN_ADCB);

    mutex_unlock(&codec_power_mutex);
#else
    /* power-down ADC section */
    cscodec_write(PWRCTL1, PWRCTL1_PDN_CHRG |
                        PWRCTL1_PDN_ADCA | PWRCTL1_PDN_ADCB);
#endif
}

void audiohw_set_recvol(int left, int right, int type)
{
#ifndef MONO_MIC
    (void) type;
#else
    if (type == AUDIO_GAIN_LINEIN)
#endif
    cscodec_write(ADCBATT, right);
    cscodec_write(ADCAATT, left);
}

void audiohw_set_monitor(bool enable)
{
    if (enable)
    {
        /* enable DSP power if it is actually disabled */
        handle_dsp_power(DSP_MODULE_MONITOR, 1);
        /* unmute ADC mixer */
        cscodec_write(AMIXACTL, 0);
        cscodec_write(AMIXBCTL, 0);
    }
    else
    {
        /* mute ADC mixer */
        cscodec_write(AMIXACTL, AMIXACTL_AMIXAMUTE);
        cscodec_write(AMIXBCTL, AMIXBCTL_AMIXBMUTE);
        /* disable DSP power if it is not being used by other modules */
        handle_dsp_power(DSP_MODULE_MONITOR, 0);
    }
}
#endif /* HAVE_RECORDING */
