# STM32 + Seeeduino Cloud Grove Live Dashboard

Firmware and a local real-time dashboard for monitoring Grove modules connected
to an STM32 NUCLEO-F446RE and a Seeeduino Cloud / Arduino Yún.

## Included

- `stm32_grove_diagnostic.ino` — STM32 I²C, analog, digital, LCD,
  thermocouple, and controlled electromagnet diagnostics.
- `seeeduino_analog_reader/seeeduino_analog_reader.ino` — Seeeduino Cloud
  I²C scanning, FM receiver discovery, analog sensor sampling, piezo peak
  capture, recorder monitoring, and quiet periodic buzzer control.
- `live_dashboard.py` — dependency-free dual serial reader and local SSE web
  server.
- `dashboard.html` — live plots and status views for both boards.

## Hardware assumptions

- STM32 NUCLEO-F446RE serial port: `/dev/cu.usbmodem11303`
- Seeeduino Cloud serial port: `/dev/cu.usbmodem11201`
- Serial rate: 115200 baud
- Dashboard URL: `http://127.0.0.1:8766`

Edit `PORTS` in `live_dashboard.py` if your device paths differ.

## Run the dashboard

```bash
python3 live_dashboard.py
```

Then open `http://127.0.0.1:8766`.

## Safety

The Grove electromagnet and buzzer are actuator outputs. Verify the complete
Grove driver modules are used rather than bare coils or loads. Gas and HCHO
signals shown by the dashboard are uncalibrated trends, not safety-certified
concentration measurements.
