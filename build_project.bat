@echo off
cd /d "%~dp0"

REM Restaurar CMakeLists original
if exist CMakeLists_backup.txt (
    copy CMakeLists_backup.txt CMakeLists.txt /Y
)

echo Limpiando directorio build...
if exist build rmdir /s /q build
mkdir build

echo Configurando CMake...
cd build
cmake .. -G "Visual Studio 17 2022" -A x64 -DCMAKE_TOOLCHAIN_FILE="..\External\vcpkg\scripts\buildsystems\vcpkg.cmake" -DVCPKG_TARGET_TRIPLET=x64-windows

if %errorlevel% neq 0 (
    echo Error en configuracion de CMake
    exit /b 1
)

echo Compilando proyecto...
cmake --build . --config Release

if %errorlevel% neq 0 (
    echo Error en compilacion
    exit /b 1
)

echo Compilacion exitosa!
pause