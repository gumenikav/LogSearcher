@echo off
if not exist build\log_files_provider_test.exe (
    echo Build the project first using build.bat
    exit /b 1
)
cd build
log_files_provider_test.exe
cd ..