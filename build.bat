@echo off
REM Zigoorat Compiler Build Script for Windows
REM Requires: gcc (MinGW or Cygwin)

echo Building Zigoorat Compiler...

gcc -std=c11 -Wall -Wextra -O2 -Isrc ^
    src\main.c ^
    src\utils\arena.c ^
    src\utils\buf.c ^
    src\utils\srcdiag.c ^
    src\compiler\ast.c ^
    src\compiler\lexer.c ^
    src\compiler\parser.c ^
    src\compiler\symbols.c ^
    src\compiler\codegen.c ^
    -o zgc.exe -lm

if %ERRORLEVEL% EQU 0 (
    echo.
    echo Build successful! zgc.exe created.
    echo.
    echo Usage:
    echo   zgc.exe program.zg -o program    Compile to executable
    echo   zgc.exe program.zg -S            Generate C source only
    echo   zgc.exe program.zg -v            Verbose output
    echo.
    echo Run the test suite:
    echo   zgc.exe tests\test_patterns.zg -o tests\tp.exe ^&^& tests\tp.exe
) else (
    echo.
    echo Build failed!
)