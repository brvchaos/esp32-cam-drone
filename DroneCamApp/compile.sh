#!/bin/bash

SDK="C:/Users/sdlgc/WorkBuddy/2026-07-04-13-53-40/android-sdk"
APP="C:/Users/sdlgc/WorkBuddy/2026-07-04-13-53-40/DroneCamApp"
BUILD="$APP/build/apk_v2.14"

echo "=== Step 1: aapt2 compile ==="
rm -rf "$BUILD/compiled_res"
mkdir -p "$BUILD/compiled_res"
"$SDK/build-tools/34.0.0/aapt2.exe" compile --dir "$APP/app/src/main/res" -o "$BUILD/compiled_res" 2>&1
if [ $? -ne 0 ]; then echo "Step 1 FAILED"; exit 1; fi
echo "OK"

echo "=== Step 2: aapt2 link ==="
FLAT_FILES=$(ls "$BUILD/compiled_res"/*.flat 2>/dev/null)
"$SDK/build-tools/34.0.0/aapt2.exe" link -o "$BUILD/app-unsigned.apk" \
  --manifest "$APP/app/src/main/AndroidManifest.xml" \
  -I "$SDK/platforms/android-34/android.jar" \
  --java "$BUILD/gen" \
  --min-sdk-version 21 \
  --target-sdk-version 34 \
  $FLAT_FILES 2>&1
if [ $? -ne 0 ]; then echo "Step 2 FAILED"; exit 1; fi
echo "OK"

echo "=== Step 3: javac ==="
rm -rf "$BUILD/classes"
mkdir -p "$BUILD/classes"
SRCDIR="$APP/app/src/main/java/com/dronecam/app"
cp "$BUILD/gen/com/dronecam/app/R.java" "$SRCDIR/R.java"
javac --release 17 \
  -cp "$SDK/platforms/android-34/android.jar;$BUILD/gen" \
  -d "$BUILD/classes" \
  "$SRCDIR/MainActivity.java" \
  "$SRCDIR/CamWebViewClient.java" \
  "$SRCDIR/CamWebChromeClient.java" \
  "$SRCDIR/CamDownloadListener.java" \
  "$SRCDIR/WebAppInterface.java" 2>&1
rm -f "$SRCDIR/R.java"
if [ $? -ne 0 ]; then echo "Step 3 FAILED"; exit 1; fi
echo "OK"

echo "=== Step 4: d8 ==="
rm -rf "$BUILD/dex"
mkdir -p "$BUILD/dex"
jar cf "$BUILD/classes.jar" -C "$BUILD/classes" "." 2>&1
"$SDK/build-tools/34.0.0/d8.bat" --output "$BUILD/dex" --lib "$SDK/platforms/android-34/android.jar" "$BUILD/classes.jar" 2>&1
if [ $? -ne 0 ]; then echo "Step 4 FAILED"; exit 1; fi
echo "OK"

echo "=== Step 5: zipalign + add dex ==="
"$SDK/build-tools/34.0.0/zipalign.exe" -f -p 4 "$BUILD/app-unsigned.apk" "$BUILD/app-aligned.apk" 2>&1
if [ $? -ne 0 ]; then echo "zipalign FAILED"; exit 1; fi
cp "$BUILD/app-aligned.apk" "$BUILD/app-final.apk"
cd "$BUILD/dex" && jar uf "$BUILD/app-final.apk" classes.dex 2>&1
if [ $? -ne 0 ]; then echo "jar uf FAILED"; exit 1; fi
echo "OK"

echo "=== Step 6: apksigner ==="
"$SDK/build-tools/34.0.0/apksigner.bat" sign \
  --ks "$APP/debug.keystore" \
  --ks-pass pass:android \
  "$BUILD/app-final.apk" 2>&1
if [ $? -ne 0 ]; then echo "apksigner FAILED"; exit 1; fi
cp "$BUILD/app-final.apk" "$APP/DroneCam.apk"
echo "=== DONE! APK: $APP/DroneCam.apk ==="
ls -lh "$APP/DroneCam.apk"
