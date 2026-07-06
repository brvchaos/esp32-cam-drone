$SDK = "C:\Users\sdlgc\WorkBuddy\2026-07-04-13-53-40\android-sdk"
$AAPT2 = "$SDK\build-tools\34.0.0\aapt2.exe"
$ANDROID_JAR = "$SDK\platforms\android-34\android.jar"
$D8 = "$SDK\build-tools\34.0.0\d8.bat"
$ZIPALIGN = "$SDK\build-tools\34.0.0\zipalign.exe"
$APKSIGNER = "$SDK\build-tools\34.0.0\apksigner.bat"

$APP = "C:\Users\sdlgc\WorkBuddy\2026-07-04-13-53-40\DroneCamApp"
$BUILD = "$APP\build\apk_v2.14"
$GEN = "$BUILD\gen"
$CLASSES = "$BUILD\classes"
$DEXDIR = "$BUILD\dex"

try {
    # Step 1: aapt2 compile
    Write-Output "=== Step 1: aapt2 compile ==="
    Remove-Item -Path "$BUILD\compiled_res" -Recurse -Force -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Force -Path "$BUILD\compiled_res" | Out-Null
    & $AAPT2 compile --dir "$APP\app\src\main\res" -o "$BUILD\compiled_res" 2>&1
    if ($LASTEXITCODE -ne 0) { throw "aapt2 compile failed" }
    Write-Output "OK"

    # Step 2: aapt2 link
    Write-Output "=== Step 2: aapt2 link ==="
    $flatFiles = (Get-ChildItem -Path "$BUILD\compiled_res" -Filter "*.flat").FullName
    & $AAPT2 link -o "$BUILD\app-unsigned.apk" --manifest "$APP\app\src\main\AndroidManifest.xml" -I "$ANDROID_JAR" --java "$GEN" --min-sdk-version 21 --target-sdk-version 34 $flatFiles 2>&1
    if ($LASTEXITCODE -ne 0) { throw "aapt2 link failed" }
    Write-Output "OK"

    # Step 3: javac
    Write-Output "=== Step 3: javac ==="
    Remove-Item -Path $CLASSES -Recurse -Force -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Force -Path $CLASSES | Out-Null
    $srcDir = "$APP\app\src\main\java\com\dronecam\app"
    Copy-Item "$GEN\com\dronecam\app\R.java" "$srcDir\R.java" -Force
    & javac --release 17 -cp "$ANDROID_JAR;$GEN" -d $CLASSES "$srcDir\MainActivity.java" "$srcDir\CamWebViewClient.java" "$srcDir\CamWebChromeClient.java" "$srcDir\CamDownloadListener.java" "$srcDir\WebAppInterface.java" 2>&1
    Remove-Item "$srcDir\R.java" -Force -ErrorAction SilentlyContinue
    if ($LASTEXITCODE -ne 0) { throw "javac failed" }
    Write-Output "OK"

    # Step 4: d8 - package classes into jar first, then d8 to dex directory
    Write-Output "=== Step 4: d8 ==="
    Remove-Item -Path $DEXDIR -Recurse -Force -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Force -Path $DEXDIR | Out-Null
    
    # Package classes into a jar
    $classesJar = "$BUILD\classes.jar"
    & jar cf "$classesJar" -C $CLASSES "." 2>&1
    if ($LASTEXITCODE -ne 0) { throw "jar cf failed" }
    
    # d8: output to an existing directory (dex files will be created there)
    & $D8 --output "$DEXDIR" --lib "$ANDROID_JAR" "$classesJar" 2>&1
    if ($LASTEXITCODE -ne 0) { throw "d8 failed" }
    Write-Output "OK - dex files in $DEXDIR"

    # Step 5: add dex to APK
    Write-Output "=== Step 5: add dex to APK ==="
    & $ZIPALIGN -f -p 4 "$BUILD\app-unsigned.apk" "$BUILD\app-aligned.apk" 2>&1
    if ($LASTEXITCODE -ne 0) { throw "zipalign failed" }
    
    # Add all .dex files to APK
    Copy-Item "$BUILD\app-aligned.apk" "$BUILD\app-final.apk" -Force
    $dexFiles = Get-ChildItem -Path $DEXDIR -Filter "*.dex" | ForEach-Object { $_.FullName }
    & jar uf "$BUILD\app-final.apk" $dexFiles 2>&1
    if ($LASTEXITCODE -ne 0) { throw "jar uf failed" }
    Write-Output "OK"

    # Step 6: apksigner
    Write-Output "=== Step 6: apksigner ==="
    $keystore = "$APP\debug.keystore"
    if (-not (Test-Path $keystore)) {
        Write-Output "Generating debug.keystore..."
        & keytool -genkey -v -keystore $keystore -storepass android -alias androiddebugkey -keypass android -keyalg RSA -keysize 2048 -validity 10000 -dname "CN=Android Debug,O=Android,C=US" 2>&1
    }
    & $APKSIGNER sign --ks $keystore --ks-pass pass:android "$BUILD\app-final.apk" 2>&1
    if ($LASTEXITCODE -ne 0) { throw "apksigner failed" }
    Copy-Item "$BUILD\app-final.apk" "$APP\DroneCam.apk" -Force
    $size = (Get-Item "$APP\DroneCam.apk").Length
    Write-Output "=== DONE! APK: $APP\DroneCam.apk ($size bytes) ==="
}
catch {
    Write-Output "FAILED: $_"
    exit 1
}
