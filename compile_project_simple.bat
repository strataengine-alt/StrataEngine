@echo off
echo Paso 1: Limpiando directorio build...
cd /d "%~dp0"
if exist build rmdir /s /q build

echo Paso 2: Construyendo vcpkg...
cd External\vcpkg
call bootstrap-vcpkg.bat
cd ..

echo Paso 3: Configurando CMake...
cmake -B build -G "Visual Studio 17 2022" -A x64 -DCMAKE_TOOLCHAIN_FILE="E:/StrataEngine/External/vcpkg/scripts/buildsystems/vcpkg.cmake"

if errorlevel 1 (
    echo Error en configuracion de CMake
    pause
    exit /b 1
)

echo Paso 4: Compilando proyecto...
cmake --build build --config Debug -- /m

if errorlevel 1 (
    echo Error en compilacion
    pause
    exit /b 1
)

echo Compilacion exitosa!
pause