#include "expander.h"

#include "board.h"
#include "driver/i2c_master.h"
#include "esp_log.h"

static const char *TAG = "expander";

#define REG_OUTPUT 1
#define REG_CONFIG 3   // 0 bits are outputs

static i2c_master_dev_handle_t s_dev;
static uint8_t s_out = 1 << EXIO_SYS_EN | 1 << EXIO_LCD_RST;

static bool write_reg(uint8_t reg, uint8_t value)
{
    const uint8_t data[] = {reg, value};
    if (s_dev && i2c_master_transmit(s_dev, data, sizeof(data), 100) == ESP_OK) return true;
    ESP_LOGW(TAG, "Write to register %d failed", reg);
    return false;
}

bool expander_init(void)
{
    const i2c_master_bus_config_t bus_cfg = {
        .i2c_port = I2C_NUM_0,
        .scl_io_num = PIN_SYS_SCL,
        .sda_io_num = PIN_SYS_SDA,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    const i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = TCA9554_ADDR,
        .scl_speed_hz = 300000,
    };
    i2c_master_bus_handle_t bus;
    if (i2c_new_master_bus(&bus_cfg, &bus) != ESP_OK || i2c_master_bus_add_device(bus, &dev_cfg, &s_dev) != ESP_OK) {
        s_dev = NULL;
    }
    // Levels first, so that no pin glitches when it becomes an output.
    return write_reg(REG_OUTPUT, s_out) &&
           write_reg(REG_CONFIG, (uint8_t)~(1 << EXIO_SYS_EN | 1 << EXIO_LCD_RST | 1 << EXIO_BL_EN));
}

void expander_set(int pin, bool high)
{
    if (high) s_out |= 1 << pin;
    else s_out &= ~(1 << pin);
    write_reg(REG_OUTPUT, s_out);
}
