# Prepare payload for phide offline installer
$ErrorActionPreference = "Stop"

$repoRoot = (Get-Item $PSScriptRoot).Parent.FullName
$payload = Join-Path $PSScriptRoot "payload"

Write-Host "======================================================================"
Write-Host " Staging payload for phide all-in-one offline installer"
Write-Host "======================================================================"

function Copy-DirTree($src, $dst, [bool]$mirror = $true) {
    New-Item -ItemType Directory -Path $dst -Force | Out-Null
    $mode = if ($mirror) { "/MIR" } else { "/E" }
    & robocopy $src $dst $mode /NFL /NDL /NJH /NJS /NC /NS | Out-Null
    if ($LASTEXITCODE -gt 7) {
        throw "robocopy failed copying $src to $dst (exit code $LASTEXITCODE)"
    }
}

# 1. Clean and initialize payload directories
if (Test-Path $payload) {
    cmd /c "attrib -r -s -h `"$payload\*.*`" /s /d >nul 2>&1 & rmdir /s /q `"$payload`" >nul 2>&1"
    if (Test-Path $payload) {
        Remove-Item -Recurse -Force $payload -ErrorAction SilentlyContinue
    }
}
New-Item -ItemType Directory -Path "$payload\assets", "$payload\include", "$payload\runtimes\mysql\bin", "$payload\runtimes\mysql\data", "$payload\runtimes\mysql\initial_data" -Force | Out-Null

# 2. Copy main application files
Write-Host "[1/6] Staging phide.exe and snippets..."
Copy-Item "$repoRoot\bin\phide.exe" "$payload\phide.exe" -Force
if (Test-Path "$repoRoot\snippets.json") {
    Copy-Item "$repoRoot\snippets.json" "$payload\snippets.json" -Force
}

# 3. Copy assets (fonts, icons, extensions, learning hub)
Write-Host "[2/6] Staging assets directory..."
Copy-DirTree "$repoRoot\assets" "$payload\assets"

# 4. Copy include\phide (Nginx and phpMyAdmin)
Write-Host "[3/6] Staging server (Nginx) and database (phpMyAdmin)..."
Copy-DirTree "$repoRoot\include\phide" "$payload\include\phide"

# Clean any stale logs and temp files from staged Nginx
if (Test-Path "$payload\include\phide\server\nginx\logs") {
    Get-ChildItem -Path "$payload\include\phide\server\nginx\logs" -Filter "*.log" | Remove-Item -Force -ErrorAction SilentlyContinue
}
if (Test-Path "$payload\include\phide\server\nginx\temp") {
    Get-ChildItem -Path "$payload\include\phide\server\nginx\temp" | Remove-Item -Recurse -Force -ErrorAction SilentlyContinue
}

# 5. Stage bundled PHP 8.5 runtime and Composer
Write-Host "[4/6] Staging bundled PHP 8.5 runtime and Composer..."
$phpSource = "C:\Users\Administrator\AppData\Local\Programs\PHP\v8.5"
if (Test-Path $phpSource) {
    Copy-DirTree $phpSource "$payload\runtimes\php"
    # Make php.ini relative and portable without BOM
    $phpIniPath = "$payload\runtimes\php\php.ini"
    if (Test-Path $phpIniPath) {
        $content = [System.IO.File]::ReadAllText($phpIniPath)
        $content = $content -replace 'extension_dir\s*=\s*".*?\\ext"', 'extension_dir = "ext"'
        # Explicitly disable opcache to prevent Windows ASLR fatal crashes
        $content = $content -replace ';?opcache\.enable\s*=.*', 'opcache.enable=0'
        $content = $content -replace ';?opcache\.enable_cli\s*=.*', 'opcache.enable_cli=0'
        $utf8NoBom = New-Object System.Text.UTF8Encoding($false)
        [System.IO.File]::WriteAllText($phpIniPath, $content, $utf8NoBom)
    }
} else {
    Write-Warning "PHP source not found at $phpSource"
}

# 6. Stage bundled MySQL / MariaDB runtime with FULL active user database
Write-Host "[5/6] Staging bundled MariaDB / MySQL runtime and user databases..."
$mysqlSource = "C:\xampp\mysql"
if (Test-Path $mysqlSource) {
    Copy-Item "$mysqlSource\bin\mysqld.exe", "$mysqlSource\bin\mysql.exe", "$mysqlSource\bin\mysqladmin.exe", "$mysqlSource\bin\*.dll" "$payload\runtimes\mysql\bin\" -Force
    Copy-DirTree "$mysqlSource\share" "$payload\runtimes\mysql\share"
    
    # Copy full database directory (including user databases auth, crud, student_crud, public, phpmyadmin, mysql, user_test, user_sd, etc.)
    # Exclude transient files: mysql.pid, ibtmp1, *.log, *.dmp, *.err
    $excludeItems = @("mysql.pid", "ibtmp1", "mysql_error.log", "mysqld.dmp")
    Get-ChildItem -Path "$mysqlSource\data" | Where-Object { 
        $excludeItems -notcontains $_.Name -and $_.Extension -ne ".err" -and $_.Extension -ne ".dmp"
    } | ForEach-Object {
        Copy-Item -Path $_.FullName -Destination "$payload\runtimes\mysql\data\" -Recurse -Force
        Copy-Item -Path $_.FullName -Destination "$payload\runtimes\mysql\initial_data\" -Recurse -Force
    }
    
    # Create clean, portable my.ini WITHOUT BOM
    $myIniPath = "$payload\runtimes\mysql\bin\my.ini"
    $origIniPath = "$mysqlSource\bin\my.ini"
    if (Test-Path $origIniPath) {
        $lines = [System.IO.File]::ReadAllLines($origIniPath)
        $cleanLines = [System.Collections.Generic.List[string]]::new()
        foreach ($line in $lines) {
            $trimmed = $line.Trim()
            if ($trimmed -match '^(basedir|datadir|tmpdir|innodb_data_home_dir|innodb_log_group_home_dir|innodb_log_arch_dir|plugin_dir|socket)\b') {
                continue
            }
            if ($trimmed -eq 'key_buffer=16M') {
                $cleanLines.Add('key_buffer_size=16M')
                continue
            }
            $cleanLines.Add($line)
        }
        $asciiEnc = [System.Text.Encoding]::ASCII
        [System.IO.File]::WriteAllLines($myIniPath, $cleanLines, $asciiEnc)
    }
} else {
    Write-Warning "MySQL source not found at $mysqlSource"
}

# 7. Stage bundled Git and GitHub CLI (gh) runtimes for PCs without git/gh installed
Write-Host "[6/7] Staging bundled Git and GitHub CLI (gh) runtimes..."
$gitSource = "C:\Program Files\Git"
if (Test-Path $gitSource) {
    New-Item -ItemType Directory -Path "$payload\runtimes\git\mingw64\libexec", "$payload\runtimes\git\usr" -Force | Out-Null
    foreach ($gitSub in @("cmd", "bin", "etc", "mingw64\bin", "mingw64\etc", "mingw64\libexec\git-core", "usr\bin", "usr\ssl")) {
        if (Test-Path "$gitSource\$gitSub") {
            Copy-DirTree "$gitSource\$gitSub" "$payload\runtimes\git\$gitSub"
        }
    }
} else {
    Write-Warning "Git source not found at $gitSource"
}

$ghSource = "C:\Program Files\GitHub CLI"
if (Test-Path $ghSource) {
    Copy-DirTree $ghSource "$payload\runtimes\gh"
    New-Item -ItemType Directory -Path "$payload\runtimes\gh\bin" -Force | Out-Null
    if ((Test-Path "$ghSource\gh.exe") -and !(Test-Path "$payload\runtimes\gh\bin\gh.exe")) {
        Copy-Item "$ghSource\gh.exe" "$payload\runtimes\gh\bin\gh.exe" -Force
    }
} else {
    Write-Warning "GitHub CLI source not found at $ghSource"
}

# 8. Stage VC++ CRT DLLs for maximum compatibility
Write-Host "[7/7] Staging VC++ runtime DLLs..."
$crtFiles = @("concrt140.dll", "msvcp140.dll", "msvcp140_1.dll", "msvcp140_2.dll", "ucrtbase.dll", "vcruntime140.dll", "vcruntime140_1.dll")
foreach ($crt in $crtFiles) {
    $src = "$mysqlSource\bin\$crt"
    if (Test-Path $src) {
        Copy-Item $src "$payload\$crt" -Force
    }
}

$measure = Get-ChildItem -Path $payload -Recurse | Measure-Object -Property Length -Sum
$sizeMB = [math]::Round($measure.Sum / 1MB, 2)
Write-Host "======================================================================"
Write-Host " Staged payload total size: $sizeMB MB across $($measure.Count) files"
Write-Host "======================================================================"
