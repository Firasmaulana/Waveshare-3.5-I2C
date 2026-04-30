#include <Arduino.h>
#include <lvgl.h>
#include <Wire.h>
#include <Adafruit_Sensor.h>
#include <Adafruit_BME280.h> 

#define DIRECT_RENDER_MODE 
#include <Arduino_GFX_Library.h>
#include "TCA9554.h"
#include "esp_lcd_touch_axs15231b.h"
#include "RTClib.h"
// --- TAMBAHAN: Library IC Power Management ---
#include "XPowersLib.h"
XPowersAXP2101 PMU;
RTC_DS3231 rtc;
bool isScreenOn = true; // Status layar saat ini

// --- Variabel Global BME280 ---
Adafruit_BME280 bme; 

enum AppMode { MODE_UNKNOWN, MODE_BME, MODE_RTC };
AppMode currentMode = MODE_UNKNOWN;

// --- Variabel Global Label LVGL untuk RTC ---
lv_obj_t * label_time;
lv_obj_t * label_date;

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

void build_bme_ui() {
    lv_obj_clean(lv_scr_act()); // Bersihkan layar dari elemen sebelumnya

    label_pres = lv_label_create(lv_scr_act());
    lv_obj_set_style_text_color(label_pres, lv_color_hex(0x000000), 0); 
    lv_obj_align(label_pres, LV_ALIGN_CENTER, 0, -60);

    label_temp = lv_label_create(lv_scr_act());
    lv_obj_set_style_text_color(label_temp, lv_color_hex(0x000000), 0); 
    lv_obj_align(label_temp, LV_ALIGN_CENTER, 0, -20);

    label_hum = lv_label_create(lv_scr_act());
    lv_obj_set_style_text_color(label_hum, lv_color_hex(0x000000), 0); 
    lv_obj_align(label_hum, LV_ALIGN_CENTER, 0, 20);

    label_status = lv_label_create(lv_scr_act());
    lv_obj_set_style_text_color(label_status, lv_color_hex(0x00FF00), 0); 
    lv_obj_align(label_status, LV_ALIGN_CENTER, 0, 60);
    
    // Set teks awal
    lv_label_set_text(label_pres, "Tekanan: -- hPa");
    lv_label_set_text(label_temp, "Suhu: -- C");
    lv_label_set_text(label_hum, "Kelembaban: -- %");
    lv_label_set_text(label_status, "Mode: BME280 Aktif");
}

void build_rtc_ui() {
    lv_obj_clean(lv_scr_act()); // Bersihkan layar

    label_time = lv_label_create(lv_scr_act());
    lv_obj_set_style_text_color(label_time, lv_color_hex(0x000000), 0); 
    // Ubah ukuran font lebih besar jika diinginkan (opsional)
    // lv_obj_set_style_text_font(label_time, &lv_font_montserrat_24, 0);
    lv_obj_align(label_time, LV_ALIGN_CENTER, 0, -20);

    label_date = lv_label_create(lv_scr_act());
    lv_obj_set_style_text_color(label_date, lv_color_hex(0x000000), 0); 
    lv_obj_align(label_date, LV_ALIGN_CENTER, 0, 20);

    label_status = lv_label_create(lv_scr_act());
    lv_obj_set_style_text_color(label_status, lv_color_hex(0x00FF00), 0); 
    lv_obj_align(label_status, LV_ALIGN_CENTER, 0, 60);

    lv_label_set_text(label_time, "Waktu: --:--:--");
    lv_label_set_text(label_date, "Tanggal: --/--/----");
    lv_label_set_text(label_status, "Mode: RTC DS3231 Aktif");
}

void read_rtc_data() {
    DateTime now = rtc.now();
    
    // Format Waktu: HH:MM:SS
    lv_label_set_text_fmt(label_time, "Waktu: %02d:%02d:%02d", now.hour(), now.minute(), now.second());
    
    // Format Tanggal: DD/MM/YYYY
    lv_label_set_text_fmt(label_date, "Tanggal: %02d/%02d/%04d", now.day(), now.month(), now.year());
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

  // Inisialisasi Bus I2C Utama
  Wire.begin(I2C_SDA, I2C_SCL);
  
  // --- Setup AXP2101 PMU (Manajemen Daya) ---
  if (PMU.init(Wire, I2C_SDA, I2C_SCL, 0x34)) {
    Serial.println("AXP2101 Ditemukan!");
    // Set agar saat ditahan 4 detik, device mati total
    PMU.setPowerKeyPressOffTime(XPOWERS_POWEROFF_4S); 
    // Bersihkan status sisa interupsi
    PMU.clearIrqStatus();
    // Aktifkan interupsi deteksi tombol ditekan sebentar (short press)
    PMU.enableIRQ(XPOWERS_AXP2101_PKEY_SHORT_IRQ); 
  } else {
    Serial.println("Gagal menemukan AXP2101! Cek koneksi.");
  }

  // --- Setup TCA9554 (IO Expander) ---
  TCA.begin();
  TCA.pinMode1(1, OUTPUT);
  TCA.write1(1, 1);
  delay(10);
  TCA.write1(1, 0);
  delay(10);
  TCA.write1(1, 1);
  delay(200);

  // --- Init Display (Hardware) ---
  if (!gfx->begin()) {
    Serial.println("gfx->begin() failed!");
  }
  gfx->fillScreen(RGB565_BLACK);

#ifdef GFX_BL
  pinMode(GFX_BL, OUTPUT);
  digitalWrite(GFX_BL, HIGH); // Nyala awal
#endif

  // --- Init LVGL ---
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
  }

  Serial.println("Setup done");
}

void detect_and_switch_module() {
    AppMode detectedMode = MODE_UNKNOWN;
    uint8_t bmeAddr = 0;

    // 1. Ping Alamat RTC (0x68)
    Wire.beginTransmission(0x68);
    if (Wire.endTransmission() == 0) {
        detectedMode = MODE_RTC;
    } 
    // 2. Ping Alamat BME (0x76 atau 0x77)
    else {
        Wire.beginTransmission(0x76);
        if (Wire.endTransmission() == 0) {
            detectedMode = MODE_BME;
            bmeAddr = 0x76;
        } else {
            Wire.beginTransmission(0x77);
            if (Wire.endTransmission() == 0) {
                detectedMode = MODE_BME;
                bmeAddr = 0x77;
            }
        }
    }

    // 3. JIKA ADA PERUBAHAN FISIK (Modul ditukar / dicabut)
    if (detectedMode != currentMode) {
        Serial.println("⚠️ Perubahan Modul Terdeteksi!");
        currentMode = detectedMode; // Perbarui status saat ini

        if (currentMode == MODE_RTC) {
            Serial.println("-> Beralih ke UI RTC DS3231");
            rtc.begin(&Wire); // Wajib inisialisasi ulang library
            build_rtc_ui();   // Gambar UI RTC
        } 
        else if (currentMode == MODE_BME) {
            Serial.println("-> Beralih ke UI BME280");
            bme.begin(bmeAddr, &Wire); // Wajib inisialisasi ulang library
            build_bme_ui();            // Gambar UI BME
        } 
        else {
            Serial.println("-> Modul Dicabut (Kosong)");
            lv_obj_clean(lv_scr_act()); // Bersihkan layar total
            
            label_status = lv_label_create(lv_scr_act());
            lv_label_set_text(label_status, "TIDAK ADA MODUL!\nSilakan pasang sensor.");
            lv_obj_set_style_text_align(label_status, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_set_style_text_color(label_status, lv_color_hex(0xFF0000), 0);
            lv_obj_align(label_status, LV_ALIGN_CENTER, 0, 0);
        }
    }
}

void loop() {
  lv_timer_handler(); 

  // --- Interval Pembaruan (Setiap 1000ms / 1 Detik) ---
  if (millis() - lastSensorRead >= 1000) { 
    lastSensorRead = millis();
    
    // 1. Pantau terus menerus apakah modul diganti/dicabut
    detect_and_switch_module();

    // 2. Baca data berdasarkan modul yang sedang menancap
    if (currentMode == MODE_BME) {
        read_sensor_data();
    } else if (currentMode == MODE_RTC) {
        read_rtc_data();
    }
  }

  // --- Deteksi Tombol PWR dari AXP2101 (Tetap Berjalan) ---
  PMU.getIrqStatus(); 
  if (PMU.isPekeyShortPressIrq()) {
      isScreenOn = !isScreenOn; 
      digitalWrite(GFX_BL, isScreenOn ? HIGH : LOW);
      PMU.clearIrqStatus(); 
  }

  delay(5);
}