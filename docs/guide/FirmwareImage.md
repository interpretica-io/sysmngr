# Firmware Image Handling

This document describes how firmware images are managed through the TR-181 data model on a
dual-bank device, over USP (TR-369) and CWMP (TR-069), and what happens to the device
configuration across a firmware upgrade.

Signature verification of firmware images is described in [FirmwareSigning.md](FirmwareSigning.md).

## 1. Data model

A dual-bank device has two `Device.DeviceInfo.FirmwareImage.{i}.` instances, one per bank. One
bank runs the current firmware, the other receives the new firmware.

| Parameter | Access | Protocol | Description |
|---|---|---|---|
| `Device.DeviceInfo.ActiveFirmwareImage` | R | CWMP, USP | Image the device is currently running |
| `Device.DeviceInfo.BootFirmwareImage` | W | CWMP, USP | Image the device boots next time |
| `Device.DeviceInfo.FirmwareImageNumberOfEntries` | R | CWMP, USP | Number of images (2) |
| `Device.DeviceInfo.MaxNumberOfActivateTimeWindows` | R | USP | Maximum TimeWindows in `Device.DeviceInfo.FirmwareImage.{i}.Activate()` (5) |
| `FirmwareImage.{i}.Name` | R | CWMP, USP | Firmware name |
| `FirmwareImage.{i}.Version` | R | CWMP, USP | Software version of the image |
| `FirmwareImage.{i}.Available` | W | CWMP, USP | Whether the image may be booted |
| `FirmwareImage.{i}.Status` | R | CWMP, USP | Image status, see [section 2](#2-status) |
| `Device.DeviceInfo.FirmwareImage.{i}.Download()` | command | USP | Download and install an image |
| `Device.DeviceInfo.FirmwareImage.{i}.Activate()` | command | USP | Activate an image, now or in a TimeWindow |
| `Device.DeviceInfo.X_IOWRT_EU_FirmwareSecurity.Certificate` | W | CWMP, USP | Certificate that signed images must chain to, see [Signed firmware](#signed-firmware) |

CWMP uses the `Download` and `ScheduleDownload` RPCs instead of the two commands (see
[section 6](#6-cwmp)).

### Vendor extensions

When vendor extensions are enabled, `Device.DeviceInfo.FirmwareImage.{i}.Download()` and `Device.DeviceInfo.FirmwareImage.{i}.Activate()` take three extra input
arguments that decide what happens to the configuration (see
[section 5](#5-configuration-over-an-upgrade)). The prefix is configurable at build time;
`X_IOWRT_EU_` is used in this document.

| Argument | Type | Default | Meaning |
|---|---|---|---|
| `X_IOWRT_EU_KeepConfig` | boolean | `true` | Keep the device configuration |
| `X_IOWRT_EU_ConfigScope` | `All` \| `UserOnly` | `All` | Which configuration is kept |
| `X_IOWRT_EU_KeepOpConf` | boolean | `true` | Keep the operator configuration (opconf) |

## 2. Status

| Status | Meaning |
|---|---|
| `Active` | The image the device is running |
| `Downloading` | A new image is being installed into this bank |
| `Available` | The image is installed and can be activated |
| `InstallationFailed` | Installing the image failed |
| `ActivationFailed` | Selecting the image for boot failed |

After a reboot the status starts again from `Active` for the running image and `Available` for
the other one.

## 3. Device.DeviceInfo.FirmwareImage.{i}.Download()

```
Device.DeviceInfo.FirmwareImage.{i}.Download()
  URL
  AutoActivate
  Username
  Password
  FileSize
  CheckSumAlgorithm
  CheckSum
  X_IOWRT_EU_KeepConfig
  X_IOWRT_EU_ConfigScope
  X_IOWRT_EU_KeepOpConf
```

`Device.DeviceInfo.FirmwareImage.{i}.Download()` installs a new image into instance `{i}`. `{i}` must be the image that is not
running; a download into the active image is refused.

The device:

1. Checks that there is enough space for `FileSize`, if given.
2. Downloads the file from `URL` (HTTP, HTTPS, FTP or `file://`).
3. Verifies `CheckSum` with `CheckSumAlgorithm` (SHA-1, SHA-224, SHA-256, SHA-384, SHA-512), if
   given.
4. Checks that the file is a valid firmware image for the device, and verifies its signature when
   signing is enforced (see [Signed firmware](#signed-firmware)).
5. Installs the image and prepares the configuration for the new firmware, according to the
   KeepConfig, ConfigScope and KeepOpConf arguments.
6. If `AutoActivate` is `true`, selects the new image for boot and reboots. If `AutoActivate` is
   `false` or not given, the image stays `Available` until it is activated.

The result is reported in `Device.LocalAgent.TransferComplete!`: `FaultCode` 0 on success,
7000 on failure, with the reason in `FaultString`.

After a reboot into the new image, `Device.DeviceInfo.Reboots.Reboot.{i}.FirmwareUpdated` and the
`FirmwareUpdated` argument of `Device.Boot!` are `true`.

Example:

```text
# do Device.DeviceInfo.FirmwareImage.2.Download() URL="https://fw.example.com/image.itb" AutoActivate=true X_IOWRT_EU_ConfigScope=UserOnly
```

### Signed firmware

When `Device.DeviceInfo.X_IOWRT_EU_FirmwareSecurity.Certificate` references a certificate, the
device only installs images signed by a signer that chains to it. An unsigned image, or one
with a signature that does not verify, is refused before anything is installed; the running
firmware is not touched, and `TransferComplete!` reports
`Firmware signature verification failed`. When the parameter is empty, any valid image is
installed.

The same check applies to firmware installed over CWMP. It covers firmware installed through the
data model only, not an upgrade done from a shell on the device. See
[FirmwareSigning.md](FirmwareSigning.md) for:

- the signed image format ([The signed image](FirmwareSigning.md#the-signed-image))
- creating the signing keys and signing images
  ([1. Create the signing material](FirmwareSigning.md#1-create-the-signing-material),
  [2. Produce signed firmware](FirmwareSigning.md#2-produce-signed-firmware))
- turning enforcement on, rotating the certificate and turning it off
  ([3. Deployment scenarios](FirmwareSigning.md#3-deployment-scenarios))
- why an image is refused ([5. Troubleshooting](FirmwareSigning.md#5-troubleshooting))

## 4. Device.DeviceInfo.FirmwareImage.{i}.Activate()

```
Device.DeviceInfo.FirmwareImage.{i}.Activate()
  TimeWindow.{i}.Start
  TimeWindow.{i}.End
  TimeWindow.{i}.Mode
  TimeWindow.{i}.UserMessage
  TimeWindow.{i}.MaxRetries
  X_IOWRT_EU_KeepConfig
  X_IOWRT_EU_ConfigScope
  X_IOWRT_EU_KeepOpConf
```

`Device.DeviceInfo.FirmwareImage.{i}.Activate()` makes `{i}` the boot image, copies the configuration to it according to the keep
arguments, and reboots the device.

### Without TimeWindow

The image is activated immediately.

### With TimeWindow

Up to 5 TimeWindows can be given. `Start` and `End` are offsets in seconds from the moment the
command is called. Rules:

- `End` and `Mode` are mandatory when `Start` is given.
- `Start` must not be greater than `End`.
- Windows must not overlap: a window must not start before the previous one ends.
- `Start` has a resolution of one minute, and is at least 60 seconds.

| Mode | Behaviour |
|---|---|
| `AnyTime` | Activate at the start of the window |
| `Immediately` | Activate at the start of the window |
| `WhenIdle` | Activate when the device is idle, checked every 5 minutes until the window ends. In the last window, activate at the end of the window even if the device never became idle |
| `ConfirmationNeeded` | Not supported |

What "idle" means depends on the deployment. It is decided by the script
`/usr/share/bbfdm/scripts/bbf_check_idle.sh`, which reports idle with exit status 0. The default
script always reports idle; a deployment can replace it, for example with a customer config
package.

To make sure the image is activated in the end, finish with a window in `AnyTime` or
`Immediately` mode, or with a `WhenIdle` window as the last one.

Example with three windows:

```text
# do Device.DeviceInfo.FirmwareImage.2.Activate() TimeWindow.1.Start=1800 TimeWindow.1.End=3600 TimeWindow.1.Mode=WhenIdle TimeWindow.2.Start=5400 TimeWindow.2.End=9000 TimeWindow.2.Mode=WhenIdle TimeWindow.3.Start=86400 TimeWindow.3.End=172800 TimeWindow.3.Mode=Immediately
```

### BootFirmwareImage

Setting `Device.DeviceInfo.BootFirmwareImage` to an image selects it for the next boot. It does
not reboot the device and does not copy the configuration again: the new image starts with the
configuration prepared when it was downloaded.

An image with `Available` set to `false` cannot be selected. `Available` cannot be set to
`false` on the active image or on the boot image.

## 5. Configuration over an upgrade

### 5.1 Settings

| Setting | Meaning |
|---|---|
| KeepConfig | `true`: keep the configuration, as selected by ConfigScope. `false`: start the new firmware with its default configuration |
| ConfigScope | `All`: keep the complete configuration. `UserOnly`: keep only the settings the user changed |
| KeepOpConf | `true`: keep the operator configuration (`opconf.json`). `false`: remove it |

With `UserOnly`, the new firmware starts from its own defaults, applies the operator
configuration again, and then puts the user settings back on top. This lets an operator change
take effect with the new firmware while keeping what the user configured.

The user settings kept with `UserOnly` are:

- the user account password
- LAN and WAN settings, including PPPoE credentials
- Wi-Fi access points and repeater settings
- firewall port forwards
- UPnP
- VoIP accounts
- LEDs
- CWMP and USP management settings and certificates
- schedules and parental control

With KeepConfig `false`, the CWMP/USP management settings and certificates are still kept, so the
device can reach its ACS or controller after the upgrade.

| KeepConfig | ConfigScope | New firmware starts with |
|---|---|---|
| `true` | `All` | The complete configuration of the old firmware |
| `true` | `UserOnly` | Firmware defaults + operator configuration + user settings |
| `false` | - | Firmware defaults + operator configuration + management settings |

KeepOpConf only matters when the new firmware does not include its own operator configuration.
When it does, that one is used.

`UserOnly`, and keeping the management settings with KeepConfig `false`, require opconf on the
device. Without opconf, `All` is used, and KeepConfig `false` keeps nothing.

### 5.2 When the configuration is taken

The configuration is prepared when the image is installed by `Device.DeviceInfo.FirmwareImage.{i}.Download()`, and taken again when
`Device.DeviceInfo.FirmwareImage.{i}.Activate()` is called. Setting `BootFirmwareImage` does not take it again, so the new image
starts with the configuration from the time of the download.

Pass the same keep arguments to `Device.DeviceInfo.FirmwareImage.{i}.Download()` and `Device.DeviceInfo.FirmwareImage.{i}.Activate()`.

## 6. CWMP

CWMP installs firmware with the `Download` RPC. The supported firmware file types are:

| FileType | Activated and rebooted | Configuration |
|---|---|---|
| `1 Firmware Upgrade Image` | yes | Per the CWMP keep settings below |
| `6 Stored Firmware Image` | no | Per the CWMP keep settings below |
| `X GENEXIS-EU UPGRADE-WITH-NOCONF` | yes | KeepConfig `false` |
| `X GENEXIS-EU UPGRADE-WITH-USERCONF` | yes | ConfigScope `UserOnly` |
| `X GENEXIS-EU UPGRADE-WITH-FULLCONF` | yes | ConfigScope `All` |

The `X GENEXIS-EU` file types are available when icwmp is built with opconf support.

When signing is enforced, every firmware file type must be a signed image, see
[Signed firmware](#signed-firmware).

With `6 Stored Firmware Image`, the image is installed but not activated. To boot it, the ACS
sets `Device.DeviceInfo.BootFirmwareImage` and sends a `Reboot` RPC.

For file types `1` and `6`, the keep settings come from the CWMP configuration, which opconf sets
from `management.cwmp` in `opconf.json`:

```json
"management": {
  "cwmp": {
    "KeepConfig": true,
    "ConfigScope": "UserOnly",
    "KeepOpConf": true
  }
}
```

When a key is not set, the default from [section 1](#vendor-extensions) applies.

`ScheduleDownload` accepts up to two time windows. The download starts at the beginning of a
window and is retried `MaxRetries` times on failure. `WindowMode` `4 Confirmation Needed` is not
supported.

After the reboot the device sends `TransferComplete`, and `4 VALUE CHANGE` when the
`SoftwareVersion` changed.
