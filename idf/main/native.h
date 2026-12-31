#pragma once
#include "driver/gpio.h"
#include "driver/uart.h"
#include "driver/usb_serial_jtag.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static uint32_t micros(){return esp_timer_get_time();}
static void delay(unsigned ms){vTaskDelay(pdMS_TO_TICKS(ms));}
static void startConsole(){
  ESP_ERROR_CHECK(gpio_set_level(GPIO_NUM_9,1));
  ESP_ERROR_CHECK(gpio_set_direction(GPIO_NUM_9,GPIO_MODE_OUTPUT));
  ESP_ERROR_CHECK(gpio_set_level(GPIO_NUM_4,1));
  ESP_ERROR_CHECK(gpio_set_direction(GPIO_NUM_4,GPIO_MODE_OUTPUT));
  auto config=USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
  ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&config));
}
static bool connected(){return usb_serial_jtag_is_connected();}
static int readConsole(){
  uint8_t c;
  return usb_serial_jtag_read_bytes(&c,1,0)==1?c:-1;
}
static void writeConsole(const uint8_t* data,unsigned n){
  usb_serial_jtag_write_bytes(data,n,pdMS_TO_TICKS(100));
}
static void flushConsole(){
  if(connected())usb_serial_jtag_wait_tx_done(pdMS_TO_TICKS(100));
}
static void startPanel(){
  uart_config_t config={};
  config.baud_rate=115200;
  config.data_bits=UART_DATA_8_BITS;
  config.parity=UART_PARITY_DISABLE;
  config.stop_bits=UART_STOP_BITS_1;
  config.source_clk=UART_SCLK_DEFAULT;
  ESP_ERROR_CHECK(uart_param_config(UART_NUM_1,&config));
  ESP_ERROR_CHECK(uart_set_pin(UART_NUM_1,5,6,UART_PIN_NO_CHANGE,UART_PIN_NO_CHANGE));
  ESP_ERROR_CHECK(uart_driver_install(UART_NUM_1,256,0,0,nullptr,0));
  // Let USB reset transitions settle before pulsing the panel's reset line.
  delay(2000);
  ESP_ERROR_CHECK(gpio_set_level(GPIO_NUM_4,0));
  delay(100);
  ESP_ERROR_CHECK(gpio_set_level(GPIO_NUM_4,1));
  delay(500);
}
static int readPanel(){
  uint8_t c;
  return uart_read_bytes(UART_NUM_1,&c,1,0)==1?c:-1;
}
static bool writePanel(const uint8_t* data){
  return uart_tx_chars(UART_NUM_1,reinterpret_cast<const char*>(data),panel::N)==panel::N;
}
