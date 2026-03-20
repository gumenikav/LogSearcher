@echo off
setlocal
if not exist build mkdir build
cd /d build
cmake .. -DCMAKE_BUILD_TYPE=Release
cmake --build . --config Release
endlocal
