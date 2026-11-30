# CabinGuard Sentinel

Child heatstroke car alarm: Arduino Uno + Streamlit parent dashboard (DBT7745 Sensors and Microcontrollers, CA4).

Detects a child in the seat (HC-SR04). When the seat is occupied and the cabin (DHT11) reaches the threshold, it lights the red LED, sounds a siren, lowers the window (servo 90°) and runs the fan until the temperature drops 1 °C below the threshold. Sensor NaN is treated as hot. The lock button (D12) toggles LOCKED/UNLOCKED and is shown on the dashboard; humidity is display-only.

## Run
```
python -m venv .venv
.venv\Scripts\pip install -r requirements.txt
.venv\Scripts\streamlit run app.py
```
Starts in Viva Demo Simulator mode. For hardware, flash `firmware/cabinguard_team/cabinguard_team.ino`, pick "Live Serial" and the port marked `[ARDUINO]`.

Serial protocol (9600 baud): board sends `T,H,D,OCC,LOCK,FAN,SRV,BUZ,THR,MODE,SIL` every second; PC sends `SET:<t>`, `VENT`, `SILENCE`, `AUTO`.
