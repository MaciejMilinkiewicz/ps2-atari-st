#include "ch32fun.h"

#include <stdbool.h>
#include <stdint.h>

#define PS2_CLOCK_PIN 1
#define PS2_DATA_PIN 2

#define X_A_PIN 0
#define X_B_PIN 3
#define Y_A_PIN 4
#define Y_B_PIN 6
#define LEFT_BUTTON_PIN 7

#define RIGHT_BUTTON_GPIO GPIOD
#define RIGHT_BUTTON_PIN 4

#define PS2_CLOCK_MASK (1u << PS2_CLOCK_PIN)
#define PS2_DATA_MASK (1u << PS2_DATA_PIN)

#define MAX_QUEUED_STEPS 2047
#define QUADRATURE_STEP_US 250

static const uint8_t quadrature_states[4] = {0x0, 0x1, 0x3, 0x2};

static uint8_t x_phase = 2;
static uint8_t y_phase = 2;
static int16_t queued_x;
static int16_t queued_y;
static uint8_t packet[3];
static uint8_t packet_index;

static bool ps2_clock_high(void)
{
    return (GPIOC->INDR & PS2_CLOCK_MASK) != 0;
}

static bool ps2_data_high(void)
{
    return (GPIOC->INDR & PS2_DATA_MASK) != 0;
}

static void write_open_drain(GPIO_TypeDef *gpio, uint8_t pin, bool release)
{
    if (release)
        gpio->BSHR = 1u << pin;
    else
        gpio->BSHR = 1u << (pin + 16u);
}

static void configure_open_drain(GPIO_TypeDef *gpio, uint8_t pin)
{
    uint32_t shift = (uint32_t)pin * 4u;
    gpio->CFGLR = (gpio->CFGLR & ~(0xFu << shift)) |
                  ((GPIO_Speed_10MHz | GPIO_CNF_OUT_OD) << shift);
}

static void render_x_phase(void)
{
    uint8_t state = quadrature_states[x_phase];
    write_open_drain(GPIOC, X_A_PIN, (state & 0x1u) != 0);
    write_open_drain(GPIOC, X_B_PIN, (state & 0x2u) != 0);
}

static void render_y_phase(void)
{
    uint8_t state = quadrature_states[y_phase];
    write_open_drain(GPIOC, Y_A_PIN, (state & 0x1u) != 0);
    write_open_drain(GPIOC, Y_B_PIN, (state & 0x2u) != 0);
}

static void set_buttons(uint8_t ps2_buttons)
{
    write_open_drain(GPIOC, LEFT_BUTTON_PIN, (ps2_buttons & 0x01u) == 0);
    write_open_drain(RIGHT_BUTTON_GPIO, RIGHT_BUTTON_PIN,
                     (ps2_buttons & 0x02u) == 0);
}

static uint32_t ticks_elapsed(uint32_t start)
{
    return funSysTick32() - start;
}

static bool wait_clock_level(bool high, uint32_t timeout_ticks)
{
    uint32_t start = funSysTick32();
    while (ps2_clock_high() != high) {
        if (ticks_elapsed(start) >= timeout_ticks)
            return false;
        Delay_Us(1);
    }
    return true;
}

static bool wait_clock_edge(bool high)
{
    if (!wait_clock_level(!high, Ticks_from_Ms(20)))
        return false;
    return wait_clock_level(high, Ticks_from_Ms(20));
}

static bool send_ps2_command(uint8_t command)
{
    uint8_t ones = 0;
    for (uint8_t bit = 0; bit < 8; ++bit)
        ones += (command >> bit) & 1u;
    bool parity_bit = (ones & 1u) == 0;

    write_open_drain(GPIOC, PS2_CLOCK_PIN, false);
    Delay_Us(120);
    write_open_drain(GPIOC, PS2_DATA_PIN, false);
    write_open_drain(GPIOC, PS2_CLOCK_PIN, true);

    if (!wait_clock_level(true, Ticks_from_Ms(20)) ||
        !wait_clock_edge(false) ||
        !wait_clock_edge(true))
        goto failed;

    for (uint8_t bit = 0; bit < 8; ++bit) {
        if (!wait_clock_edge(false))
            goto failed;
        write_open_drain(GPIOC, PS2_DATA_PIN,
                         ((command >> bit) & 1u) != 0);
        if (!wait_clock_edge(true))
            goto failed;
    }

    if (!wait_clock_edge(false))
        goto failed;
    write_open_drain(GPIOC, PS2_DATA_PIN, parity_bit);
    if (!wait_clock_edge(true))
        goto failed;

    if (!wait_clock_edge(false))
        goto failed;
    write_open_drain(GPIOC, PS2_DATA_PIN, true);
    if (!wait_clock_edge(true))
        goto failed;

    if (!wait_clock_edge(false) || !wait_clock_edge(true))
        goto failed;

    bool acknowledged = !ps2_data_high();
    write_open_drain(GPIOC, PS2_DATA_PIN, true);
    return acknowledged;

failed:
    write_open_drain(GPIOC, PS2_DATA_PIN, true);
    write_open_drain(GPIOC, PS2_CLOCK_PIN, true);
    return false;
}

static int16_t decode_delta(uint8_t value)
{
    return (value & 0x80u) != 0 ? (int16_t)value - 256 : value;
}

static int16_t clamp_queue(int32_t value)
{
    if (value > MAX_QUEUED_STEPS)
        return MAX_QUEUED_STEPS;
    if (value < -MAX_QUEUED_STEPS)
        return -MAX_QUEUED_STEPS;
    return (int16_t)value;
}

static void add_packet_motion(void)
{
    int16_t dx = decode_delta(packet[1]);
    int16_t dy = decode_delta(packet[2]);

    if ((packet[0] & 0x40u) != 0)
        dx = (packet[0] & 0x10u) != 0 ? -127 : 127;
    if ((packet[0] & 0x80u) != 0)
        dy = (packet[0] & 0x20u) != 0 ? -127 : 127;

    queued_x = clamp_queue((int32_t)queued_x + dx);
    queued_y = clamp_queue((int32_t)queued_y + dy);
    set_buttons(packet[0]);
}

static void accept_ps2_byte(uint8_t value)
{
    if (packet_index == 0) {
        if ((value & 0x08u) == 0)
            return;
        packet[0] = value;
        packet_index = 1;
        return;
    }

    packet[packet_index++] = value;
    if (packet_index == 3) {
        add_packet_motion();
        packet_index = 0;
    }
}

static uint8_t rx_bit_index;
static uint8_t rx_byte;
static uint8_t rx_parity;

static void receive_ps2_rising_edge(void)
{
    bool bit = ps2_data_high();

    if (rx_bit_index == 0) {
        if (!bit) {
            rx_bit_index = 1;
            rx_byte = 0;
            rx_parity = 0;
        }
        return;
    }

    if (rx_bit_index <= 8) {
        if (bit) {
            rx_byte |= (uint8_t)(1u << (rx_bit_index - 1u));
            ++rx_parity;
        }
    } else if (rx_bit_index == 9) {
        if (bit)
            ++rx_parity;
    } else {
        if (bit && (rx_parity & 1u) != 0)
            accept_ps2_byte(rx_byte);
        rx_bit_index = 0;
        return;
    }

    ++rx_bit_index;
}

static void advance_x(void)
{
    if (queued_x > 0) {
        x_phase = (uint8_t)((x_phase + 1u) & 0x03u);
        --queued_x;
        render_x_phase();
    } else if (queued_x < 0) {
        x_phase = (uint8_t)((x_phase + 3u) & 0x03u);
        ++queued_x;
        render_x_phase();
    }
}

static void advance_y(void)
{
    if (queued_y > 0) {
        y_phase = (uint8_t)((y_phase + 1u) & 0x03u);
        --queued_y;
        render_y_phase();
    } else if (queued_y < 0) {
        y_phase = (uint8_t)((y_phase + 3u) & 0x03u);
        ++queued_y;
        render_y_phase();
    }
}

static void initialize_gpio(void)
{
    RCC->APB2PCENR |= RCC_APB2Periph_GPIOC | RCC_APB2Periph_GPIOD;

    configure_open_drain(GPIOC, PS2_CLOCK_PIN);
    configure_open_drain(GPIOC, PS2_DATA_PIN);
    configure_open_drain(GPIOC, X_A_PIN);
    configure_open_drain(GPIOC, X_B_PIN);
    configure_open_drain(GPIOC, Y_A_PIN);
    configure_open_drain(GPIOC, Y_B_PIN);
    configure_open_drain(GPIOC, LEFT_BUTTON_PIN);
    configure_open_drain(RIGHT_BUTTON_GPIO, RIGHT_BUTTON_PIN);

    write_open_drain(GPIOC, PS2_CLOCK_PIN, true);
    write_open_drain(GPIOC, PS2_DATA_PIN, true);
    write_open_drain(GPIOC, LEFT_BUTTON_PIN, true);
    write_open_drain(RIGHT_BUTTON_GPIO, RIGHT_BUTTON_PIN, true);
    render_x_phase();
    render_y_phase();
}

int main(void)
{
    SystemInit();
    initialize_gpio();

    while (!send_ps2_command(0xF4))
        Delay_Ms(250);

    bool previous_clock = ps2_clock_high();
    uint32_t previous_tick = funSysTick32();
    uint32_t step_ticks = Ticks_from_Us(QUADRATURE_STEP_US);
    uint32_t step_accumulator = 0;

    for (;;) {
        bool current_clock = ps2_clock_high();
        if (!previous_clock && current_clock)
            receive_ps2_rising_edge();
        previous_clock = current_clock;

        uint32_t now = funSysTick32();
        step_accumulator += now - previous_tick;
        previous_tick = now;

        while (step_accumulator >= step_ticks) {
            step_accumulator -= step_ticks;
            advance_x();
            advance_y();
        }
    }
}
