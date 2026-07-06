@echo off
set SDK=C:\Users\sdlgc\WorkBuddy\2026-07-04-13-53-40\android-sdk
set APP=C:\Users\sdlgc\WorkBuddy\2026-07-04-13-53-40\DroneCamApp
set BUILD=%APP%\build\apk_v2.13
set AAPT2=%SDK%\build-tools\34.0.0\aapt2.exe
set MANIFEST=%APP%\app\src\main\AndroidManifest.xml
set ANDROID_JAR=%SDK%\platforms\android-34\android.jar
set OUT=%BUILD%\app-unsigned.apk
set GEN=%BUILD%\gen
set RES=%BUILD%\compiled_res

echo Step 2: aapt2 link...
if not exist "%GEN%" mkdir "%GEN%"
"%AAPT2%" link -o "%OUT%" --manifest "%MANIFEST%" -I "%ANDROID_JAR%" "%RES%\*.flat" --java "%GEN%" --min-sdk-version 21 --target-sdk-version 34 2>&1
echo Exit code: %ERRORLEVEL%
echo Checking R.java...
dir /s "%GEN%\R.java" 2>nul || echo R.java NOT found
pause
