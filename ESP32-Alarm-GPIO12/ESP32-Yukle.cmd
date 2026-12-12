@echo off
setlocal
pushd "%~dp0"
echo Hangar - ALARM GPIO12 - COM11 - 345392 bytes
echo Arduino Seri Monitor ve ESP32'ye bagli panel kapali olmali.
esptool.exe --chip esp32s3 --port COM11 --baud 460800 --before default-reset --after hard-reset write-flash @flash_args
set "FLASH_CODE=%ERRORLEVEL%"
if "%FLASH_CODE%"=="0" (
  echo Yukleme tamamlandi. Panel.html dosyasindan ESP32 baglantisini acabilirsin.
) else (
  echo Yukleme tamamlanamadi. Yukaridaki hata mesajini paylas.
)
popd
pause
exit /b %FLASH_CODE%


