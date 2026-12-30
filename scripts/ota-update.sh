#!/usr/bin/env bash
# Build, upload over WiFi, and wait for the board to come back.
# The board's name comes from HOSTNAME in include/config/config.h.

cd "$(dirname "$0")/.." || exit 1

HOSTNAME_VALUE=$(sed -nE 's/^#define[[:space:]]+HOSTNAME[[:space:]]+"([^"]+)".*/\1/p' include/config/config.h)
if [ -z "$HOSTNAME_VALUE" ]; then
	echo "HOSTNAME not found in include/config/config.h" >&2
	exit 1
fi
DEVICE_HOST="$HOSTNAME_VALUE.local"

# With OTA_REQUIRE_PASSWORD false the board checks no login, and curl must not
# offer one: digest sends an empty first request, which the board answers with 400.
# Otherwise log in as "admin": set OTA_PASSWORD for a non-interactive run, or curl asks.
REQUIRE_PASSWORD=$(sed -nE 's/^#define[[:space:]]+OTA_REQUIRE_PASSWORD[[:space:]]+(true|false).*/\1/p' include/config/config.h)
LOGIN_ARGS=()
if [ "$REQUIRE_PASSWORD" != "false" ]; then
	LOGIN_ARGS=(--digest -u "admin${OTA_PASSWORD:+:$OTA_PASSWORD}")
fi

pio run -e esp32s3 &&
	curl --fail "${LOGIN_ARGS[@]}" -F "firmware=@.pio/build/esp32s3/firmware.bin" "http://$DEVICE_HOST/ota" &&
	printf "\nWaiting for device.." &&
	until nc -z "$DEVICE_HOST" 80; do
		printf ".";
		sleep 1;
	done &&
	printf "\nDone\n"
