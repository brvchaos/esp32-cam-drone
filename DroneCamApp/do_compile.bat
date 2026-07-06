@echo off
setlocal enabledelayedexpansion

set SDK=C:\Users\sdlgc\WorkBuddy\2026-07-04-13-53-40\android-sdk
set APP=C:\Users\sdlgc\WorkBuddy\2026-07-04-13-53-40\DroneCamApp
set BUILD=%APP%\build\apk_v2.14
set AAPT2=%SDK%\build-tools\34.0.0\aapt2.exe
set ANDROID_JAR=%SDK%\platforms\android-34\android.jar
set D8=%SDK%\build-tools\34.0.0\d8.bat
set ZIPALIGN=%SDK%\build-tools\34.0.0\zipalign.exe
set APKSIGNER=%SDK%\build-tools\34.0.0\apksigner.bat

echo === Step 1: aapt2 compile ===
if exist "%BUILD%\compiled_res" rmdir /s /q "%BUILD%\compiled_res"
mkdir "%BUILD%\compiled_res" 2>nul
"%AAPT2%" compile --dir "%APP%\app\src\main\res" -o "%BUILD%\compiled_res" 2>&1
if errorlevel 1 goto :fail
echo OK

echo === Step 2: aapt2 link ===
if exist "%BUILD%\app-unsigned.apk" del "%BUILD%\app-unsigned.apk"
set FLAT_FILES=
for %%f in ("%BUILD%\compiled_res\*.flat") do set FLAT_FILES=!FLAT_FILES! "%%f"
"%AAPT2%" link -o "%BUILD%\app-unsigned.apk" --manifest "%APP%\app\src\main\AndroidManifest.xml" -I "%ANDROID_JAR%" --java "%BUILD%\gen" --min-sdk-version 21 --target-sdk-version 34 %FLAT_FILES% 2>&1
if errorlevel 1 goto :fail
echo OK

echo === Step 3: javac ===
if exist "%BUILD%\classes" rmdir /s /q "%BUILD%\classes"
mkdir "%BUILD%\classes" 2>nul
set SRCDIR=%APP%\app\src\main\java\com\dronecam\app
copy "%BUILD%\gen\com\dronecam\app\R.java" "%SRCDIR%\R.java" >nul
javac --release 17 -cp "%ANDROID_JAR%;%BUILD%\gen" -d "%BUILD%\classes" "%SRCDIR%\MainActivity.java" "%SRCDIR%\CamWebViewClient.java" "%SRCDIR%\CamWebChromeClient.java" "%SRCDIR%\CamDownloadListener.java" "%SRCDIR%\WebAppInterface.java" 2>&1
del "%SRCDIR%\R.java" 2>nul
if errorlevel 1 goto :fail
echo OK

echo === Step 4: d8 ===
if exist "%BUILD%\dex" rmdir /s /q "%BUILD%\dex"
mkdir "%BUILD%\dex" 2>nul
jar cf "%BUILD%\classes.jar" -C "%BUILD%\classes" "." 2>&1
if errorlevel 1 goto :fail
"%D8%" --output "%BUILD%\dex" --lib "%ANDROID_JAR%" "%BUILD%\classes.jar" 2>&1
if errorlevel 1 goto :fail
echo OK

echo === Step 5: add dex to APK ===
"%ZIPALIGN%" -f -p 4 "%BUILD%\app-unsigned.apk" "%BUILD%\app-aligned.apk" 2>&1
if errorlevel 1 goto :fail
copy "%BUILD%\app-aligned.apk" "%BUILD%\app-final.apk" >nul
jar uf "%BUILD%\app-final.apk" -C "%BUILD%\dex" "classes.dex" 2>&1
if errorlevel 1 goto :fail
echo OK

echo === Step 6: apksigner ===
"%APKSIGNER%" sign --ks "%APP%\debug.keystore" --ks-pass pass:android "%BUILD%\app-final.apk" 2>&1
if errorlevel 1 goto :fail
copy "%BUILD%\app-final.apk" "%APP%\DroneCam.apk" >nul
echo === DONE! APK: %APP%\DroneCam.apk ===
goto :eof

:fail
echo FAILED at step %~nx0
exit /b 1
