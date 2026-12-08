/* Only the v2 fields used by the HAL. Real Linux ABI is checked by ARM builds. */
#ifndef TEST_HAL_GPIO_H
#define TEST_HAL_GPIO_H
#include <stdint.h>
#define GPIO_V2_GET_LINE_IOCTL 10
#define GPIO_V2_LINE_GET_VALUES_IOCTL 11
#define GPIO_V2_LINE_SET_VALUES_IOCTL 12
#define GPIO_V2_LINE_FLAG_OUTPUT 1
#define GPIO_V2_LINE_FLAG_INPUT 2
#define GPIO_V2_LINE_FLAG_EDGE_RISING 4
#define GPIO_V2_LINE_FLAG_EDGE_FALLING 8
#define GPIO_V2_LINE_ATTR_ID_OUTPUT_VALUES 2
struct gpio_v2_line_attribute { uint32_t id; uint64_t values; };
struct gpio_v2_line_config_attribute { gpio_v2_line_attribute attr; uint64_t mask; };
struct gpio_v2_line_config { uint64_t flags; uint32_t num_attrs; gpio_v2_line_config_attribute attrs[10]; };
struct gpio_v2_line_request {
    uint32_t offsets[64]; char consumer[32]; gpio_v2_line_config config;
    uint32_t num_lines, event_buffer_size; int fd;
};
struct gpio_v2_line_values { uint64_t bits, mask; };
struct gpio_v2_line_event { uint64_t timestamp_ns; uint32_t id; };
#endif
