@echo off
setlocal EnableDelayedExpansion

set JDK17=C:\Users\sdlgc\jdk17\jdk-17.0.9+8
set SDK=C:\Users\sdlgc\WorkBuddy\2026-07-04-13-53-40\android-sdk
set APP=C:\Users\sdlgc\WorkBuddy\2026-07-04-13-53-40\DroneCamApp
set BUILD=%APP%\build\gradle-debug
set AAPT2=%SDK%\build-tools\34.0.0\aapt2.exe
set D8=%SDK%\build-tools\34.0.0\d8.bat
set ZIPALIGN=%SDK%\build-tools\34.0.0\zipalign.exe
set APKSIGNER=%SDK%\build-tools\34.0.0\apksigner.bat

echo === Cleaning build dir ===
if exist "%BUILD%" rmdir /s /q "%BUILD%"
mkdir "%BUILD%\compiled_res"
mkdir "%BUILD%\gen"
mkdir "%BUILD%\classes"
mkdir "%BUILD%\dex"

echo === Step 1: aapt2 compile ===
"%AAPT2%" compile --dir "%APP%\app\src\main\res" -o "%BUILD%\compiled_res" 2>&1
if errorlevel 1 goto :fail

echo === Step 2: aapt2 link ===
set FLAT_FILES=
for %%f in ("%BUILD%\compiled_res\*.flat") do set FLAT_FILES=!FLAT_FILES! "%%f"
"%AAPT2%" link -o "%BUILD%\app-unsigned.apk" --manifest "%APP%\app\src\main\AndroidManifest.xml" -I "%SDK%\platforms\android-34\android.jar" --java "%BUILD%\gen" --min-sdk-version 21 --target-sdk-version 34 !FLAT_FILES! 2>&1
if errorlevel 1 goto :fail

echo === Step 3: javac ===
set SRCDIR=%APP%\app\src\main\java\com\dronecam\app
copy "%BUILD%\gen\com\dronecam\app\R.java" "%SRCDIR%\R.java" >nul
"%JDK17%\bin\javac.exe" --release 17 -cp "%SDK%\platforms\android-34\android.jar;%BUILD%\gen" -d "%BUILD%\classes" "%SRCDIR%\MainActivity.java" "%SRCDIR%\CamWebViewClient.java" "%SRCDIR%\CamWebChromeClient.java" "%SRCDIR%\CamDownloadListener.java" "%SRCDIR%\WebAppInterface.java" 2>&1
del "%SRCDIR%\R.java"
if errorlevel 1 goto :fail

echo === Step 4: d8 ===
"%JDK17%\bin\java.exe" -jar "%SDK%\build-tools\34.0.0\lib\d8.jar" --output "%BUILD%\dex" --lib "%SDK%\platforms\android-34\android.jar" "%BUILD%\classes\com\dronecam\app\*.class" 2>&1
if errorlevel 1 goto :fail

echo === Step 5: add dex to apk ===
copy "%BUILD%\app-unsigned.apk" "%BUILD%\app-signed.apk" >nul
"%JDK17%\bin\jar.exe" uf "%BUILD%\app-signed.apk" -C "%BUILD%\dex" classes.dex 2>&1
if errorlevel 1 goto :fail

echo === Step 6: zipalign ===
"%ZIPALIGN%" -f -p 4 "%BUILD%\app-signed.apk" "%BUILD%\app-aligned.apk" 2>&1
if errorlevel 1 goto :fail

echo === Step 7: apksigner ===
if not exist "%APP%\debug.keystore" (
    "%JDK17%\bin\keytool.exe" -genkey -v -keystore "%APP%\debug.keystore" -storepass android -alias androiddebugkey -keypass android -keyalg RSA -keysize 2048 -validity 10000 -dname "CN=Android Debug,O=Android,C=US" 2>&1
)
"%APKSIGNER%" sign --ks "%APP%\debug.keystore" --ks-pass pass:android "%BUILD%\app-aligned.apk" 2>&1
if errorlevel 1 goto :fail

copy "%BUILD%\app-aligned.apk" "%APP%\DroneCam.apk" /y >nul
echo === DONE! APK at: %APP%\DroneCam.apk ===
goto :eof

:fail
echo === BUILD FAILED ===
exit /b 1

:eof
endlocal
