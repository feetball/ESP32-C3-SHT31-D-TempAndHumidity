# Copy this file to publish.config.local.ps1 and fill in your values.
# publish.config.local.ps1 is gitignored so your server details never get committed.

# SMB share where firmware.bin and the .version file get copied
$DestShare  = "\\fileserver\files"

# HTTP base URL the devices poll for OTA updates (no trailing slash).
# Must match OTA_BASE_URL in include/secrets.h.
$OtaBaseUrl = "http://fileserver:4021/files"
