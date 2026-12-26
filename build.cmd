@echo off
rem Windows/MSVC build (PGXS, i.e. the Makefile, does not support MSVC).
rem
rem Output, laid out so PostgreSQL 18 can use it without installing:
rem   build\tessera.dll
rem   build\extension\tessera.control, tessera--*.sql
rem with, in postgresql.conf of a dev cluster:
rem   dynamic_library_path   = '$libdir;<this directory>/build'
rem   extension_control_path = '$system;<this directory>/build'
rem To install for real, copy the .dll into the installation's lib\ and the
rem other two into share\extension\ (needs admin rights).
rem
rem Windows will not overwrite a DLL a running backend has loaded, but it will
rem rename it, so the old one is moved aside: sessions that already loaded it
rem keep it until they reconnect, new sessions get the new one.
rem Override PG or VCVARS to point at other installations.
setlocal
if "%PG%"=="" set "PG=C:\Program Files\PostgreSQL\18"
if "%VCVARS%"=="" set "VCVARS=C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
call "%VCVARS%" >nul || exit /b 1
cd /d "%~dp0"
if not exist build\extension mkdir build\extension
del /q build\*.dll.old 2>nul
if exist build\tessera.dll ren build\tessera.dll tessera-%RANDOM%.dll.old || exit /b 1
cl /nologo /std:c11 /O2 /W3 /wd4244 /wd4267 /we4013 /MD /LD ^
   /I"%PG%\include\server\port\win32_msvc" /I"%PG%\include\server\port\win32" ^
   /I"%PG%\include\server" /I"%PG%\include" ^
   /Fobuild\ src\layout.c src\convert.c src\io.c src\ops.c src\compare.c ^
   /link /OUT:build\tessera.dll /IMPLIB:build\tessera.lib "%PG%\lib\postgres.lib" || exit /b 1
copy /y tessera.control build\extension\ >nul || exit /b 1
del /q build\extension\tessera--*.sql 2>nul
copy /y sql\tessera--*.sql build\extension\ >nul || exit /b 1
echo built build\tessera.dll
