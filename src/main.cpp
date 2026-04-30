#include <Arduino.h>
#include <lvgl.h>
#include <Wire.h>
#include <Adafruit_Sensor.h>
#include <Adafruit_BME280.h> 

#define DIRECT_RENDER_MODE 
#include <Arduino_GFX_Library.h>
#include "TCA9554.h"
#include "esp_lcd_touch_axs15231b.h"

// --- TAMBAHAN: Library IC Power Management ---
#include "XPowersLib.h"
XPowersAXP2101 PMU;
bool isScreenOn = true; // Status layar saat ini

// --- Variabel Global BME280 ---
Adafruit_BME280 bme; 

// --- Variabel Global Label LVGL ---
lv_obj_t * label_pres; 
lv_obj_t * label_temp;
lv_obj_t * label_hum;
lv_obj_t * label_status;

// --- Variabel Timing ---
unsigned long lastSensorRead = 0;
const unsigned long sensorInterval = 2000;

#define GFX_BL 6  

#define LCD_QSPI_CS   12
#define LCD_QSPI_CLK  5
#define LCD_QSPI_D0   1
#define LCD_QSPI_D1   2
#define LCD_QSPI_D2   3
#define LCD_QSPI_D3   4

#define I2C_SDA       8
#define I2C_SCL       7

TCA9554 TCA(0x20);

Arduino_DataBus *bus = new Arduino_ESP32QSPI(LCD_QSPI_CS, LCD_QSPI_CLK, LCD_QSPI_D0, LCD_QSPI_D1, LCD_QSPI_D2, LCD_QSPI_D3);
Arduino_GFX *gfx = new Arduino_AXS15231B(bus, -1 /* RST */, 0 /* rotation */, false, 320, 480);

uint32_t screenWidth;
uint32_t screenHeight;
uint32_t bufSize;
lv_disp_draw_buf_t draw_buf;
lv_color_t *disp_draw_buf1;
lv_color_t *disp_draw_buf2;
lv_disp_drv_t disp_drv;

#if LV_USE_LOG != 0
void my_print(const char *buf) {
  Serial.printf(buf);
  Serial.flush();
}
#endif

void my_disp_flush(lv_disp_drv_t *disp_drv, const lv_area_t *area, lv_color_t *color_p) {
  uint32_t w = (area->x2 - area->x1 + 1);
  uint32_t h = (area->y2 - area->y1 + 1);

#if (LV_COLOR_16_SWAP != 0)
  gfx->draw16bitBeRGBBitmap(area->x1, area->y1, (uint16_t *)&color_p->full, w, h);
#else
  gfx->draw16bitRGBBitmap(area->x1, area->y1, (uint16_t *)&color_p->full, w, h);
#endif

  lv_disp_flush_ready(disp_drv);
}

void my_touchpad_read(lv_indev_drv_t *indev_drv, lv_indev_data_t *data) {
  touch_data_t touch_data;
  bsp_touch_read();

  if (bsp_touch_get_coordinates(&touch_data)) {
    data->state = LV_INDEV_STATE_PR;
    data->point.x = touch_data.coords[0].x;
    data->point.y = touch_data.coords[0].y;
  } else {
    data->state = LV_INDEV_STATE_REL;
  }
}

// --- Fungsi Pembacaan Sensor BME280 ---
void read_sensor_data() {
  float temp = bme.readTemperature();
  float hum = bme.readHumidity();
  float pres = bme.readPressure() / 100.0F; 

  if (isnan(temp) || isnan(hum) || isnan(pres)) {
    Serial.println("Gagal membaca dari sensor BME!");
    lv_label_set_text(label_status, "Status: ERROR");
    lv_obj_set_style_text_color(label_status, lv_color_hex(0xFF0000), 0);
    return;
  }

  int temp_int = (int)temp;
  int temp_dec = abs((int)(temp * 10) % 10); 
  int hum_int = (int)hum;
  int hum_dec = abs((int)(hum * 10) % 10);
  int pres_int = (int)pres;
  int pres_dec = abs((int)(pres * 10) % 10);

  lv_label_set_text_fmt(label_pres, "Tekanan: %d.%d hPa", pres_int, pres_dec);
  lv_label_set_text_fmt(label_temp, "Suhu: %d.%d C", temp_int, temp_dec);
  lv_label_set_text_fmt(label_hum, "Kelembaban: %d.%d %%", hum_int, hum_dec);

  lv_label_set_text(label_status, "Status: OK");
  lv_obj_set_style_text_color(label_status, lv_color_hex(0x00FF00), 0);
}

void setup() {
#ifdef DEV_DEVICE_INIT
  DEV_DEVICE_INIT();
#endif

  Serial.begin(115200);

  Wire.begin(I2C_SDA, I2C_SCL);
  
  if (PMU.init(Wire, I2C_SDA, I2C_SCL, 0x34)) {
    Serial.println("AXP2101 Ditemukan!");
    
    // Set agar saat ditahan 4 detik, device mati total
    PMU.setPowerKeyPressOffTime(XPOWERS_POWEROFF_4S); 
    
    // Reset semua status interupsi sisa
    PMU.clearIrqStatus();
    
    // --- PERBAIKAN: Aktifkan pendeteksi ketukan singkat (Short Press) ---
    PMU.enableIRQ(XPOWERS_AXP2101_PKEY_SHORT_IRQ); 
  } else {
    Serial.println("Gagal menemukan AXP2101! Cek koneksi.");
  }

  // Setup TCA9554
  TCA.begin();
  TCA.pinMode1(1, OUTPUT);
  TCA.write1(1, 1);
  delay(10);
  TCA.write1(1, 0);
  delay(10);
  TCA.write1(1, 1);
  delay(200);

  // Inisialisasi BME280
  unsigned status = bme.begin(0x76, &Wire);  
  if (!status) {
      Serial.println("Tidak dapat menemukan sensor BME280! Cek koneksi kabel.");
  }

  // Init Display
  if (!gfx->begin()) {
    Serial.println("gfx->begin() failed!");
  }
  gfx->fillScreen(RGB565_BLACK);

#ifdef GFX_BL
  pinMode(GFX_BL, OUTPUT);
  digitalWrite(GFX_BL, HIGH); // Nyala awal
#endif

  lv_init();

#if LV_USE_LOG != 0
  lv_log_register_print_cb(my_print); 
#endif

  screenWidth = gfx->width();
  screenHeight = gfx->height();

  bsp_touch_init(&Wire, -1, 0, screenWidth, screenHeight);

#ifdef DIRECT_RENDER_MODE
  bufSize = screenWidth * screenHeight;
#else
  bufSize = screenWidth * 80;
#endif

  disp_draw_buf1 = (lv_color_t *)heap_caps_malloc(bufSize * 2, MALLOC_CAP_8BIT);
  disp_draw_buf2 = (lv_color_t *)heap_caps_malloc(bufSize * 2, MALLOC_CAP_8BIT);

  if (!disp_draw_buf1 || !disp_draw_buf2) {
    Serial.println("LVGL disp_draw_buf allocate failed!");
  } else {
    lv_disp_draw_buf_init(&draw_buf, disp_draw_buf1, disp_draw_buf2, bufSize);
    lv_disp_drv_init(&disp_drv);
    disp_drv.hor_res = screenWidth;
    disp_drv.ver_res = screenHeight;
    disp_drv.flush_cb = my_disp_flush;
    disp_drv.draw_buf = &draw_buf;
#ifdef DIRECT_RENDER_MODE
    disp_drv.full_refresh = true;
#endif
    lv_disp_drv_register(&disp_drv);

    static lv_indev_drv_t indev_drv;
    lv_indev_drv_init(&indev_drv);
    indev_drv.type = LV_INDEV_TYPE_POINTER;
    indev_drv.read_cb = my_touchpad_read;
    lv_indev_drv_register(&indev_drv);

    label_pres = lv_label_create(lv_scr_act());
    lv_label_set_text(label_pres, "Tekanan: -- hPa");
    lv_obj_set_style_text_color(label_pres, lv_color_hex(0x000000), 0); 
    lv_obj_align(label_pres, LV_ALIGN_CENTER, 0, -60);

    label_temp = lv_label_create(lv_scr_act());
    lv_label_set_text(label_temp, "Suhu: -- C");
    lv_obj_set_style_text_color(label_temp, lv_color_hex(0x000000), 0); 
    lv_obj_align(label_temp, LV_ALIGN_CENTER, 0, -20);

    label_hum = lv_label_create(lv_scr_act());
    lv_label_set_text(label_hum, "Kelembaban: -- %");
    lv_obj_set_style_text_color(label_hum, lv_color_hex(0x000000), 0); 
    lv_obj_align(label_hum, LV_ALIGN_CENTER, 0, 20);

    label_status = lv_label_create(lv_scr_act());
    lv_label_set_text(label_status, "Status: --");
    lv_obj_set_style_text_color(label_status, lv_color_hex(0x000000), 0); 
    lv_obj_align(label_status, LV_ALIGN_CENTER, 0, 60);
  }

  Serial.println("Setup done");
}

void loop() {
  lv_timer_handler(); 

  if (millis() - lastSensorRead >= sensorInterval) {
    lastSensorRead = millis();
    read_sensor_data();
  }

  // --- PERBAIKAN: Ambil data status terbaru dari IC via I2C ---
  PMU.getIrqStatus(); 

  // --- Cek apakah tombol ditekan sebentar ---
  if (PMU.isPekeyShortPressIrq()) {
      isScreenOn = !isScreenOn; // Toggle status
      
      if (isScreenOn) {
          digitalWrite(GFX_BL, HIGH); 
          Serial.println("Layar NYALA");
      } else {
          digitalWrite(GFX_BL, LOW);  
          Serial.println("Layar MATI");
      }
      
      // Reset status agar tidak dieksekusi berulang kali
      PMU.clearIrqStatus(); 
  }

  delay(5);
}