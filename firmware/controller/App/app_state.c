#include "app_state.h"

volatile int g_armed_latch = 0;
volatile int g_page = 0;
volatile int g_rf_mode = 0;
volatile int g_estop = 0;

volatile uint32_t g_log_tx = 0;
volatile uint32_t g_batt_mv_sim = 0;

volatile uint32_t g_hb_input = 0;
volatile uint32_t g_hb_rc = 0;
volatile uint32_t g_hb_tlm = 0;
volatile uint32_t g_hb_ui = 0;
volatile uint32_t g_hb_led = 0;
volatile uint32_t g_hb_log = 0;
volatile uint32_t g_hb_mon = 0;

volatile uint32_t g_key_r_clicks = 0;
volatile uint32_t g_key_r_longs = 0;
volatile uint32_t g_page_switches = 0;

volatile uint32_t g_nrf_config = 0;
volatile uint32_t g_reset_cause = 0;
volatile uint32_t g_stack_min[7] = {0};
