# Security: TLS vs AES

[Documentation index](README.md) · [فارسی](../fa/security-aes.md)


TLS and AirNgin application-layer AES are separate layers.

## TLS

The SDK's MQTT transport uses TLS on port 8883 with certificate and hostname verification. This protects device-to-broker traffic against passive observation and common MITM/tampering threats when trust is configured correctly.

Official AirNgin page: [https://docs.airngin.com/fa/docs/tutorial-security/device-security-with-tls/](https://docs.airngin.com/fa/docs/tutorial-security/device-security-with-tls/)

## PLAIN does not mean plaintext transport

With `CONFIG_AIRNGIN_USE_AES=n`, the AirNgin application payload remains normal JSON, but MQTT is still inside TLS.

## Application-layer AES

With `CONFIG_AIRNGIN_USE_AES=y`, the current SDK uses its AirNgin AES-256-GCM envelope and `/AES` topics for the main Direct Device command/publish path.

Current implementation requirements:

- 32-byte key supplied as Base64
- 12-byte nonce
- 16-byte authentication tag
- trusted clock for envelope timestamp validation
- no plaintext fallback

Managed mode receives the encryption key through provisioning; external mode uses `airngin_cloud_credentials_t.encryption_key`.

## Diagnostics

Normal diagnostics may print AES envelope metadata but not decrypted plaintext. Decrypted data is visible only when secret diagnostics are explicitly enabled. Never log the AES key.

## Validation guidance

The repository includes host/build tests for crypto and transport. Validate interoperability with your real AirNgin project/server and target hardware before a production release.

## Non-TLS MQTT

SDK 1.6.0 has no public production API for switching transport TLS at runtime. The test console exposes status; any insecure test command remains unsupported until a server-side plaintext endpoint is independently confirmed.
