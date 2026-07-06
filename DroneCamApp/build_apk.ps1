# DroneCam APK 编译脚本 - 自动查找 Android SDK
# 用法: powershell -ExecutionPolicy Bypass -File build_apk.ps1

Write-Host "=== DroneCam APK 编译脚本 ===" -ForegroundColor Cyan

# 1. 查找 Android SDK
$sdkPaths = @(
    "C:\Users\sdlgc\WorkBuddy\2026-07-04-13-53-40\android-sdk",
    "D:\Android\Sdk",
    "C:\Android\Sdk",
    "$env:LOCALAPPDATA\Android\Sdk",
    "$env:APPDATA\Android\Sdk"
)

$androidHome = $null
foreach ($p in $sdkPaths) {
    if (Test-Path "$p\build-tools") {
        $androidHome = $p
        Write-Host "找到 Android SDK: $p" -ForegroundColor Green
        break
    }
}

if (-not $androidHome) {
    # 从环境变量读取
    $androidHome = $env:ANDROID_HOME
    if (-not $androidHome -or -not (Test-Path "$androidHome\build-tools")) {
        Write-Host "未找到 Android SDK，请手动设置 `$env:ANDROID_HOME" -ForegroundColor Red
        exit 1
    }
}

# 2. 查找最新 build-tools 版本
$buildTools = Get-ChildItem "$androidHome\build-tools" | Sort-Object Name -Descending | Select-Object -First 1
$buildToolsPath = $buildTools.FullName
Write-Host "使用 build-tools: $($buildTools.Name)" -ForegroundColor Green

$aapt2 = "$buildToolsPath\aapt2.exe"
$d8 = "$buildToolsPath\d8.bat"
$zipalign = "$buildToolsPath\zipalign.exe"
$apksigner = "$buildToolsPath\apksigner.bat"

# 3. 查找 android.jar
$platformDir = Get-ChildItem "$androidHome\platforms" | Sort-Object Name -Descending | Select-Object -First 1
$androidJar = "$($platformDir.FullName)\android.jar"
Write-Host "使用 android.jar: $androidJar" -ForegroundColor Green

# 4. 设置项目路径
$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$projectDir = if (Test-Path "$scriptDir\app") { $scriptDir } else { "$scriptDir\DroneCamApp" }
$buildDir = "$projectDir\build"
$apkDir = "$buildDir\apk"
$classesDir = "$buildDir\classes"
$dexDir = "$buildDir\dex"
$genDir = "$buildDir\gen"  # R.java 生成目录

Write-Host "项目目录: $projectDir" -ForegroundColor Cyan

# 5. 创建构建目录
New-Item -ItemType Directory -Force -Path $apkDir, $classesDir, $dexDir, $genDir | Out-Null

# 6. aapt2 compile 资源
Write-Host "`n[1/7] aapt2 compile 资源..." -ForegroundColor Yellow
$resDir = "$projectDir\app\src\main\res"
& $aapt2 compile --dir $resDir -o $apkDir 2>&1 | Out-Null
if ($LASTEXITCODE -ne 0) { Write-Host "aapt2 compile 失败" -ForegroundColor Red; exit 1 }

# 7. aapt2 link
Write-Host "[2/7] aapt2 link..." -ForegroundColor Yellow
$manifest = "$projectDir\app\src\main\AndroidManifest.xml"
$flatFiles = Get-ChildItem "$apkDir" -Filter "*.flat" | ForEach-Object { $_.FullName }
& $aapt2 link $flatFiles -I $androidJar -o "$apkDir\app.apk" --manifest $manifest --auto-add-overlay --java "$genDir" 2>&1
if ($LASTEXITCODE -ne 0) { Write-Host "aapt2 link 失败" -ForegroundColor Red; exit 1 }
# 检查 R.java 是否生成
if (-not (Test-Path "$genDir\com\dronecam\app\R.java")) {
    Write-Host "警告: R.java 未生成，尝试手动创建..." -ForegroundColor Yellow
}

# 8. javac 编译 Java
Write-Host "[3/7] javac 编译 Java..." -ForegroundColor Yellow
$srcDir = "$projectDir\app\src\main\java"
$javaFiles = Get-ChildItem "$srcDir\com\dronecam\app" -Filter *.java | ForEach-Object { $_.FullName }
& javac --release 17 -cp "$androidJar;$genDir" -d $classesDir $javaFiles 2>&1
if ($LASTEXITCODE -ne 0) { Write-Host "javac 编译失败" -ForegroundColor Red; exit 1 }

# 9. d8 转换 class 为 dex
Write-Host "[4/7] d8 转换 dex..." -ForegroundColor Yellow
$classFiles = Get-ChildItem $classesDir -Recurse -Filter *.class | ForEach-Object { $_.FullName }
& $d8 $classFiles --output $dexDir 2>&1
if ($LASTEXITCODE -ne 0) { Write-Host "d8 转换失败" -ForegroundColor Red; exit 1 }

# 10. jar 打包
Write-Host "[5/7] jar 打包..." -ForegroundColor Yellow
Copy-Item "$dexDir\classes.dex" -Destination "$apkDir\classes.dex" -Force
$apkPath = "$projectDir\DroneCam.apk"
& jar uf "$apkDir\app.apk" -C $apkDir classes.dex 2>&1 | Out-Null

# 11. zipalign
Write-Host "[6/7] zipalign 对齐..." -ForegroundColor Yellow
& $zipalign -f 4 "$apkDir\app.apk" $apkPath 2>&1 | Out-Null
if ($LASTEXITCODE -ne 0) { Write-Host "zipalign 失败" -ForegroundColor Red; exit 1 }

# 12. apksigner 签名
Write-Host "[7/7] apksigner 签名..." -ForegroundColor Yellow
$keystore = "$projectDir\debug.keystore"
if (-not (Test-Path $keystore)) {
    Write-Host "生成 debug.keystore..." -ForegroundColor Yellow
    & keytool -genkey -v -keystore $keystore -storepass android -keypass android -keyalg RSA -keysize 2048 -validity 10000 -alias androiddebugkey -dname "CN=Android Debug,O=Android,C=US" 2>&1 | Out-Null
}
& $apksigner sign --ks $keystore --ks-pass pass:android $apkPath 2>&1 | Out-Null
if ($LASTEXITCODE -ne 0) { Write-Host "apksigner 签名失败" -ForegroundColor Red; exit 1 }

Write-Host "`n=== 编译成功 ===" -ForegroundColor Green
Write-Host "APK 路径: $apkPath" -ForegroundColor Cyan
Write-Host "大小: $((Get-Item $apkPath).Length) bytes" -ForegroundColor Cyan
