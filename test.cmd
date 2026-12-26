@echo off
rem Run the regression tests against a running server where the extension
rem is available (see build.cmd), like `make installcheck`.
rem pg_regress needs diff on PATH, e.g. from Git: C:\Program Files\Git\usr\bin
rem Connection: PGHOST, PGPORT, PGUSER, PGPASSWORD as usual.
setlocal
if "%PG%"=="" set "PG=C:\Program Files\PostgreSQL\18"
cd /d "%~dp0"
"%PG%\lib\pgxs\src\test\regress\pg_regress.exe" --bindir="%PG%\bin" ^
   --inputdir=test --outputdir=test --dbname=contrib_regression ^
   setup text access convert edit compare storage dead_type
