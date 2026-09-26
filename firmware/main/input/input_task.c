/*
 * Input task: TCA8418 events + side power button -> logical keys.
 * Modifiers work chorded (hold SHIFT) or sticky (tap SHIFT, then key).
 * SPDX-License-Identifier: Apache-2.0
 */
#include <string.h>

#include "board_pins.h"
#include "cp/keys.h"
#include "driver/gpio.h"
#include "esp_timer.h"
#include "firmware.h"
#include "freertos/task.h"

#define REPEAT_DELAY_MS 400
#define REPEAT_RATE_MS 60
#define POWER_HOLD_MS 2000

static SemaphoreHandle_t s_irq;
static cp_keymap_t s_km;
static bool s_held[CP_PK_COUNT];
static bool s_mod_used[CP_PK_COUNT];

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static void IRAM_ATTR key_isr(void *arg)
{
    BaseType_t hp = pdFALSE;
    xSemaphoreGiveFromISR(s_irq, &hp);
    if (hp) portYIELD_FROM_ISR();
}

static void post_key(const cp_key_t *k)
{
    cp_event_t e = {.type = CP_EV_KEY, .key = *k};
    fw_post_event(&e, pdMS_TO_TICKS(50));
}

static bool repeatable(uint8_t code)
{
    return code == K_UP || code == K_DOWN || code == K_LEFT || code == K_RIGHT || code == K_DEL ||
           code == K_PGUP || code == K_PGDN;
}

static void input_task(void *arg)
{
    uint8_t ev[10];
    cp_key_t rep = {0};
    int rep_pk = -1;
    uint32_t rep_next = 0, pwr_down_at = 0;
    bool pwr_down = false, pwr_hold_sent = false;
    for (;;) {
        xSemaphoreTake(s_irq, pdMS_TO_TICKS(20));
        uint32_t now = now_ms();
        int n = tca8418_read_events(ev, (int)sizeof(ev));
        for (int i = 0; i < n; i++) {
            bool press = ev[i] & 0x80;
            int code = ev[i] & 0x7F;
            if (code < 1 || code > CP_PK_COUNT) continue; /* GPI events etc. */
            uint8_t pk = (uint8_t)(code - 1);
            bool is_mod = pk == CP_PK_SHIFT || pk == CP_PK_FN;
            s_held[pk] = press;
            if (is_mod) {
                if (press) {
                    s_mod_used[pk] = false;
                } else if (!s_mod_used[pk]) {
                    cp_key_t dummy;
                    cp_keymap_press(&s_km, pk, false, false, now, &dummy); /* tap = sticky toggle */
                }
                continue;
            }
            if (!press) {
                if (pk == rep_pk) rep_pk = -1;
                continue;
            }
            if (s_held[CP_PK_SHIFT]) s_mod_used[CP_PK_SHIFT] = true;
            if (s_held[CP_PK_FN]) s_mod_used[CP_PK_FN] = true;
            cp_key_t k;
            if (cp_keymap_press(&s_km, pk, s_held[CP_PK_SHIFT], s_held[CP_PK_FN], now, &k)) {
                post_key(&k);
                if (repeatable(k.code)) {
                    rep = k;
                    rep.repeat = true;
                    rep_pk = pk;
                    rep_next = now + REPEAT_DELAY_MS;
                }
            }
        }
        if (rep_pk >= 0 && (int32_t)(now - rep_next) >= 0) {
            post_key(&rep);
            rep_next = now + REPEAT_RATE_MS;
        }
        /* side power button (active low) */
        bool down = gpio_get_level(PIN_PWR_BTN_N) == 0;
        if (down && !pwr_down) {
            pwr_down = true;
            pwr_down_at = now;
            pwr_hold_sent = false;
        } else if (down && !pwr_hold_sent && now - pwr_down_at >= POWER_HOLD_MS) {
            cp_key_t k = {.code = K_POWER_HOLD};
            post_key(&k);
            pwr_hold_sent = true;
        } else if (!down && pwr_down) {
            pwr_down = false;
            if (!pwr_hold_sent && now - pwr_down_at >= 30) {
                cp_key_t k = {.code = K_POWER};
                post_key(&k);
            }
        }
    }
}

void input_task_start(void)
{
    s_irq = xSemaphoreCreateBinary();
    cp_keymap_init(&s_km);
    gpio_set_intr_type(PIN_KEY_INT_N, GPIO_INTR_NEGEDGE);
    gpio_install_isr_service(0);
    gpio_isr_handler_add(PIN_KEY_INT_N, key_isr, NULL);
    xTaskCreatePinnedToCore(input_task, "input", 4096, NULL, 6, NULL, 0);
}
