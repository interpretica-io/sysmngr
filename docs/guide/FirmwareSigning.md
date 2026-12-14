# Firmware Signing

How to sign firmware images and how to make a device require them.

A device requires signed firmware only when a certificate is bound to it. Nothing is bound out of
the box, so a device that is never configured for this behaves exactly as it always has, whether the
image it installs is signed or not.

> **The check is enforced in `fwbank` only — a direct `sysupgrade` bypasses it entirely.**
>
> Verification happens in `fwbank`, so it covers firmware arriving through the data model
> (`Device.DeviceInfo.FirmwareImage.{i}.Download()` over CWMP/USP) and any `ubus call fwbank upgrade`.
> It does **not** cover `sysupgrade <image>` run from a shell, a bootloader or rescue-mode flash, or
> anything else writing the flash directly — those install whatever they are given, signed or not,
> on an enforcing device just the same.
>
> Signing therefore protects the *remote management* path. It is not a defence against someone with
> shell or physical access to the device; that is what verified boot would address, and it is out of
> scope here. Keep shell access closed if the signing guarantee is meant to hold.

## How a device decides

| | |
|---|---|
| Control | `Device.DeviceInfo.X_IOWRT_EU_FirmwareSecurity.Certificate` — a reference to a `Device.Security.Certificate.{i}.` |
| Empty | Open. Any image installs. |
| Set | Enforcing, as long as that certificate is still installed. Only an image whose signer chains to it installs. |
| Where it runs | `fwbank`, before `sysupgrade` is called at all |
| On refusal | The image is not installed, the running firmware is untouched, and the reason comes back on the `Download()` fault and in the TransferComplete event |

Reading the parameter back *is* the enforcement state — there is no separate on/off switch, and
there is no way to turn enforcement off other than clearing the binding over an authenticated
session.

`sysupgrade` itself is unchanged and performs no signature check of its own — see the note above.

## The signed image

```
+---------------------------------------+
| image                                 |  fw_size bytes, plain, at offset 0
| detached CMS signature                |  cms_size bytes
| fw_size                               |  uint32, big endian
| cms_size                              |  uint32, big endian
+---------------------------------------+
```

The image is untouched at offset 0, so anything that consumes a plain image still can. An unsigned
image, or one carrying the old 256-byte RSA trailer, fails the size check on an enforcing device and
is refused — re-sign before binding a certificate to a fleet.

Once an enforcing device has verified an image it cuts the signature back off, so nothing further
down the upgrade path is handed bytes that were never covered by the signature. A device with
nothing bound verifies nothing and leaves the file as it arrived.

## 1. Create the signing material

Once, on a machine you control. The private keys never leave it; only the CA certificate is ever
installed on a device.

```sh
# the CA whose certificate devices will trust
openssl ecparam -genkey -name prime256v1 -out firmware_ca.key
openssl req -x509 -new -key firmware_ca.key -sha256 -days 3650 \
	-subj "/O=Example/CN=Example Firmware CA" -out firmware_ca.pem

# the signer used for day-to-day signing, issued under that CA
openssl ecparam -genkey -name prime256v1 -out fw_signer.key
openssl req -new -key fw_signer.key -subj "/O=Example/CN=fw-signer-01" -out fw_signer.csr
printf 'extendedKeyUsage=codeSigning\n' > signer_ext.cnf
openssl x509 -req -in fw_signer.csr -CA firmware_ca.pem -CAkey firmware_ca.key \
	-CAcreateserial -sha256 -days 730 -extfile signer_ext.cnf -out fw_signer.pem
```

Sign with the signer, not with the CA key. A leaked signer is replaced by issuing a new one under
the same CA, which needs no change on any device.

ECDSA P-256 is the default here because the key and the signature are a fraction of the size of the
RSA equivalent at the same security level — a 302-byte key against 2.5 kB, and ~830 bytes of
signature in every image against ~1.4 kB. Use `secp384r1` in place of `prime256v1` for a larger
margin.

> **RSA works exactly the same.** Nothing on the device cares which algorithm is used — the
> algorithm travels inside the signature and the certificate, and `fwbank` passes both to OpenSSL
> untouched. Keep an existing RSA CA if you have one; generate its keys with
> `openssl genrsa -out firmware_ca.key 4096` and `openssl genrsa -out fw_signer.key 3072` and leave
> the rest of this guide unchanged. A device can also be rotated from an RSA anchor to an ECDSA one
> with no firmware change (scenario E).
>
> Ed25519 cannot be used: `openssl cms -sign` rejects it with `no default digest`, and verifying it
> would need the whole image held in memory on the device.

## 2. Produce signed firmware

### In the image build

Set both in `menuconfig` (paths relative to the build tree or absolute):

| Symbol | Meaning |
|---|---|
| `FIRMWARE_SIGNING_KEY` | signer private key (`fw_signer.key`) |
| `FIRMWARE_SIGNING_CERT` | signer certificate (`fw_signer.pem`) |
| `FIRMWARE_SIGNING_CA` | anchor to preinstall on the device, see scenario C |

Both key and certificate are required together; setting one without the other fails the build rather
than producing a half-signed image. With both empty the build prints `Not signing image` and
produces exactly what it produced before.

### In CI, after the build

Leave the build unsigned and sign the artifact, so the private key stays with the runner:

```sh
feeds/targets/iopsys-common/iopsys-sign-image.sh \
	-i sysupgrade.itb -c "$FW_SIGNER_PEM" -k "$FW_SIGNER_KEY"
```

### By hand

For an image the build did not sign:

```sh
scripts/sign-firmware.sh -i last.itb -c fw_signer.pem -k fw_signer.key -o last-signed.itb
```

Without `-o` it signs in place.

### Check an image before shipping it

The same script verifies, running exactly what `fwbank` runs:

```sh
scripts/sign-firmware.sh -i last-signed.itb -v firmware_ca.pem
```

It exits zero only if a device bound to `firmware_ca.pem` would accept the image, so it can gate a
release in CI. Use it on every image before binding a certificate to a fleet, and after issuing a new
signer — verifying with the CA the devices hold is what catches a signer they will not accept.

On success it also prints the `dmcli` commands that install that same certificate on a device, ready
to paste, with the certificate's Subject so you can pick the right instance — the scenarios below
spell out what they do.

## 3. Deployment scenarios

### A. Ship open, stay open

Nothing to do. Confirm a device is in this state:

```sh
dmcli get Device.DeviceInfo.X_IOWRT_EU_FirmwareSecurity.Certificate    # empty
```

Signing images anyway costs nothing and means a fleet can be switched later without a firmware
respin.

### B. Turn enforcement on for a deployed device

Over an authenticated CWMP/USP session.

1. Install the CA certificate into the device's certificate store. `Bundle` takes the PEM text
   (hex-encoded PEM is also accepted):

   ```sh
   dmcli do "Device.Security.AddCABundle()" \
   	Name=firmware-ca Bundle="$(cat firmware_ca.pem)"
   ```

   Quote the command name — an unquoted `()` is a syntax error in the device shell. It returns the
   bundle it created, for example `Device.Security.CABundle.1`. The certificate to bind is the one
   that bundle references:

   ```sh
   dmcli get Device.Security.CABundle.1.CACertificates    # e.g. Device.Security.Certificate.3
   ```

   Do not use `AddCertificateBundle()` for this: it installs a certificate together with its private
   key, and refuses a certificate without one with fault **7264, Failed To Import Private Key**.

2. Bind it:

   ```sh
   dmcli set Device.DeviceInfo.X_IOWRT_EU_FirmwareSecurity.Certificate Device.Security.Certificate.3
   ```

   Enforcement is active from this point. Use the **instance path** here, not a file path — the
   device stores the certificate's location itself, which is why the parameter reads back as an
   instance path while `uci` shows a file under `/etc/secmngr/certs/`.

3. Confirm, then prove it with a real upgrade before moving on to the rest of the fleet:

   ```sh
   dmcli get Device.DeviceInfo.X_IOWRT_EU_FirmwareSecurity.Certificate
   dmcli do "Device.DeviceInfo.FirmwareImage.2.Download()" URL=https://.../signed.itb AutoActivate=1
   ```

Enforcement is per-device, so this can roll out one device or one fleet at a time with no
coordination between them.

### C. Enforcing from first boot

For units that must leave the factory already enforcing. One build option, no per-target files:

```
CONFIG_FIRMWARE_SIGNING_CA="certs/vendor-firmware-ca.pem"
```

It sits next to `FIRMWARE_SIGNING_KEY` and `FIRMWARE_SIGNING_CERT`, so everything the signing
feature needs is configured in one place. The path is absolute or relative to the build root. The
sysmngr package installs that certificate as
`/etc/secmngr/certs/firmware-ca.pem`, secmngr's `40-secmngr-certs` registers it on first boot so it
appears under `Device.Security.Certificate.{i}.`, and sysmngr's `50-sysmngr-firmware-security` then
binds it. A unit therefore enforces from its first boot with nothing provisioned remotely.

Leave the option empty and none of this is installed — that is the shipped default (scenario A).

The binding is seeded **once**, guarded by `sysmngr.firmware_security.seeded`. uci-defaults scripts
re-run after every firmware upgrade, so without that flag an operator who deliberately cleared the
binding would find it silently restored by the next upgrade. A factory reset clears the flag along
with everything else and the unit is seeded again, which is the intended behaviour.

### D. Operator with no ACS or USP controller

An operator with no management channel can still sign their own firmware, without anything being
provisioned at runtime and without any private key being exchanged. The device ships trusting the
vendor CA (scenario C) and the operator signs under a certificate issued by it.

1. The operator generates a key and a CSR, and sends only the CSR:

   ```sh
   openssl ecparam -genkey -name prime256v1 -out operator_signer.key
   openssl req -new -key operator_signer.key \
   	-subj "/O=Operator/CN=operator-fw-signer" -out operator_signer.csr
   ```

2. The vendor issues the certificate under its CA and returns it:

   ```sh
   printf 'extendedKeyUsage=codeSigning\n' > signer_ext.cnf
   openssl x509 -req -in operator_signer.csr -CA firmware_ca.pem -CAkey firmware_ca.key \
   	-CAcreateserial -sha256 -days 730 -extfile signer_ext.cnf -out operator_signer.pem
   ```

3. The operator signs with it:

   ```sh
   scripts/sign-firmware.sh -i last.itb -c operator_signer.pem -k operator_signer.key
   ```

The device accepts the image because the signer chains to the CA it already trusts. Revoking that
operator's ability to sign means rotating the CA on the devices (scenario E).

### E. Rotate the anchor

Install the new certificate and re-point the binding. Same commands as scenario B, and the
switch takes effect on the next upgrade:

```sh
dmcli do "Device.Security.AddCABundle()" \
	Name=firmware-ca-2027 Bundle="$(cat firmware_ca_2027.pem)"
dmcli get Device.Security.CABundle.2.CACertificates    # e.g. Device.Security.Certificate.4
dmcli set Device.DeviceInfo.X_IOWRT_EU_FirmwareSecurity.Certificate Device.Security.Certificate.4
```

Images signed under the old CA stop being accepted the moment the binding moves, so publish
firmware signed under the new CA first. Switching an operator from the vendor's chain to their own
is this same operation.

### F. Stop enforcing

```sh
dmcli set Device.DeviceInfo.X_IOWRT_EU_FirmwareSecurity.Certificate ""
```

The device accepts unsigned images again. There is deliberately no local or physical way to do this
— whoever controls the management session controls the trust anchor.

Deleting the bound certificate from `Device.Security.` has the same effect: the parameter reads back
empty, and the device logs a warning and installs the next image unverified. If you meant to keep
enforcing, install the certificate again and re-bind it.

## 4. Checking a device

```sh
dmcli get Device.DeviceInfo.X_IOWRT_EU_FirmwareSecurity.             # what it is bound to
uci get sysmngr.firmware_security.certificate                        # the file it verifies against
ls -l /etc/secmngr/certs/                                            # the file is really there
logread -e sysmngr.fwbank                                            # why an upgrade was refused
```

`Certificate` reads back the instance it is bound to, so follow it for everything about the anchor
itself — algorithm, subject, issuer, validity:

```sh
dmcli get Device.Security.Certificate.2.
```

An empty read-back means nothing is bound — either it never was, or the certificate it pointed at
has since been deleted. The device is not enforcing in either case.

A refused upgrade logs one line and returns `Firmware signature verification failed` on the
`Download()` fault.

## 5. Troubleshooting

| Symptom | Cause | Fix |
|---|---|---|
| `verify: <file> is not a signed image` | Unsigned, or the old 256-byte trailer format | Sign it with the current scheme |
| `verify: signature of <file> does not verify against <cert>` | Signed under a different CA, or the image was modified after signing | Check which CA is bound; re-sign |
| Same, for a delegated signer | The signer was not issued by the CA the device is bound to | Re-issue it under that CA |
| `verify: bound certificate <path> is gone, installing … unverified` | The certificate was deleted or the seeded path is wrong | Install it again and re-bind, if the device should still enforce |
| `unsuitable certificate purpose` when verifying by hand | `-purpose any` missing from a hand-written `openssl` command | Use `sign-firmware.sh -v`, which passes it |
| Every upgrade refused right after a factory reset | The seeded binding points at a certificate the image does not carry | Check `CONFIG_FIRMWARE_SIGNING_CA` and that `/etc/secmngr/certs/firmware-ca.pem` exists |
| Enforcement gone after an upgrade | The upgrade ran with `KeepConfig=false`, which resets configuration | Expected; re-bind, or upgrade with configuration kept |

## 6. Worth knowing

- **Only the `fwbank` path is gated.** A direct `sysupgrade`, a rescue flash, or anything writing the
  flash device bypasses verification completely. Signing secures remote upgrades, not local access.
- **Nothing is checked at boot.** Only firmware entering the device is verified, not what is already
  flashed.
- **Certificate expiry is not enforced.** A device that has not reached NTP boots at the epoch and
  would otherwise reject everything, so validity dates are not checked. There is no anti-rollback
  bound either — an older correctly-signed image installs.
- **`Download(X_IOWRT_EU_KeepConfig=false)`** wipes configuration, and the binding with it, exactly
  as a factory reset does.
- **A CA bundle cannot be bound, only a single certificate.** Binding a bundle would let every CA in
  it sign firmware.

## 7. Quick test

Throwaway CA, dummy image, no device — checks that signing and verification agree before any of it
goes near a fleet:

```sh
mkdir /tmp/fwsign-test && cd /tmp/fwsign-test
openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 -nodes \
	-keyout ca.key -out ca.pem -days 30 -subj "/CN=Test FW CA"
openssl req -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 -nodes \
	-keyout signer.key -out signer.csr -subj "/CN=test-signer"
printf 'extendedKeyUsage=codeSigning\n' > ext.cnf
openssl x509 -req -in signer.csr -CA ca.pem -CAkey ca.key -CAcreateserial -sha256 \
	-days 30 -extfile ext.cnf -out signer.pem
head -c 1M /dev/urandom > image.bin

scripts/sign-firmware.sh -i image.bin -c signer.pem -k signer.key
scripts/sign-firmware.sh -i image.bin -v ca.pem          # must succeed

printf 'X' | dd of=image.bin bs=1 seek=100 conv=notrunc  # corrupt the body
scripts/sign-firmware.sh -i image.bin -v ca.pem          # must fail
```

On a device, the same check end to end: bind a certificate, then try an image signed under a
different CA.

```sh
dmcli get Device.DeviceInfo.X_IOWRT_EU_FirmwareSecurity.Certificate  # a Certificate instance path
dmcli do "Device.DeviceInfo.FirmwareImage.2.Download()" URL=https://.../wrongly-signed.itb
logread -e sysmngr.fwbank
```

The `Download()` must fault with `Firmware signature verification failed`, `logread` must show the
refusal, and the device must still be running its old firmware. Repeat with a correctly signed image
and it installs.
