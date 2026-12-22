@echo off
setlocal DisableDelayedExpansion
set "SSL_CERT_FILE=%~dp0..\..\certs\localbox-ca-bundle.pem"
if not exist "%SSL_CERT_FILE%" (
    echo LocalBox CA bundle is missing. Start the LocalBox server first. 1>&2
    exit /b 2
)
if "%~1"=="" exit /b 2
%*
exit /b %errorlevel%
