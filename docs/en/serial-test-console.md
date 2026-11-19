# Serial Test Console

[Documentation index](README.md) · [فارسی](../fa/serial-test-console.md)


The unified console is a development/hardware-validation feature of the **root application**, not a production SDK UI.

Enable:

```text
CONFIG_AIRNGIN_SERIAL_TEST_CONSOLE=y
```

Serial Monitor:

```text
Baud rate   : 115200
Line ending : LF
Send as     : Text
```

Prompt: `airngin>`

## Commands

```text
help
status

publish <key> <value>
report <key> <value>

db set <key> <value>
db get <key>
db delete <key>

sms center <code>
sms user <code>
push user <code>

time utc
time tehran
time show
time off

mqtt tls status

prov status
prov start
prov cancel
```

Database commands are shown only when Cloud Database is compiled in.

Example:

```text
airngin> status
airngin> publish ch1 on
airngin> db set greeting "hello world"
airngin> db get greeting
airngin> sms center 1002
airngin> time tehran
airngin> time show
```

SMS/push and Cloud Database may be billable. The console never triggers them automatically; one entered command produces one public API request.

`mqtt tls status` reports TLS and AES separately. The dangerous insecure-MQTT test compile switch must never be treated as proof that a plaintext server endpoint exists.
