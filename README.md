# Barrier Gate ESP8266

Proyek ini adalah sistem **Barrier Gate otomatis** menggunakan **ESP8266 (Wemos D1 Mini)**.  
Fitur utama:

- **Async WebServer + WebSocket** untuk monitoring & kontrol real-time  
- **Dashboard Web** menampilkan:
  - Status sensor ultrasonik
  - Posisi servo gate
  - Mode kontrol (otomatis/manual)
- **Config Form** untuk menyimpan parameter:
  - Threshold sensor
  - Timer buka/tutup
  - Sudut servo (open/close)
  - Mode (smooth/direct)
- **Konfigurasi tersimpan di LittleFS** (`/config.json`)

## 📌 Hardware yang digunakan
- Wemos D1 Mini (ESP8266)
- 2x Sensor Ultrasonik HC-SR04
- Servo MG996R
- Barrier Gate mekanis
