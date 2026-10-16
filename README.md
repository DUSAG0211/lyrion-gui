# Lyrion Touch 0.5.51

Focused fix for intermittent LMS/Spotty browse failures:
- Persistent CLI status subscription automatically reconnects if the TCP socket drops.
- LMS/Spotty browse requests use a longer 5s HTTP response timeout and one retry.
- No changes to cover decoding, fonts, UI navigation, or status parsing.

Build: `pio run`
Upload: `pio run -t upload --upload-port COM3`
