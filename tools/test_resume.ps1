$ErrorActionPreference='Stop'
$root=Split-Path -Parent $PSScriptRoot
$compiler=if($env:LIGHTBLOCK_COMPILER_ROOT){$env:LIGHTBLOCK_COMPILER_ROOT}else{Join-Path $root 'build/native-toolchain/Compiler'}
$dir=Join-Path $root ('.local/resume-'+[guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $dir -Force | Out-Null
$exe=Join-Path $dir 'test.exe'
& (Join-Path $compiler 'bin/clang++.exe') --target=x86_64-w64-mingw32 -DUNICODE -D_UNICODE -DWINVER=0x0A00 -D_WIN32_WINNT=0x0A00 -std=c++23 -Os -static -municode -I (Join-Path $root 'build') (Join-Path $root 'native/tests/download_resume.cpp') -lwinhttp -lbcrypt -lshlwapi -lole32 -o $exe
if($LASTEXITCODE){throw 'Resume test compile failed'}
& $exe $dir
if($LASTEXITCODE){throw "Resume test failed at step $LASTEXITCODE"}
