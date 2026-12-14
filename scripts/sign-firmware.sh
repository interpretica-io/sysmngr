#!/bin/sh -e
# SPDX-License-Identifier: BSD-3-Clause
#
# Sign a firmware image for the fwbank verification in files/etc/sysmngr/fwbank,
# for images that are not signed by the image build, or check an already signed
# one the way the device does. Layout:
#
#   image || detached-CMS || fw_size(4, big endian) || cms_size(4, big endian)

# Two 32-bit big-endian sizes, without depending on xxd being installed.
be32() {
	printf "$(printf '\\%03o\\%03o\\%03o\\%03o' \
		$(( ($1 >> 24) & 255 )) $(( ($1 >> 16) & 255 )) \
		$(( ($1 >> 8) & 255 )) $(( $1 & 255 )))"
}

usage() {
	echo "Usage: $(basename "$0") -i image -c signer_cert -k signer_key [-o output]"
	echo "       $(basename "$0") -i image -v ca_cert"
	echo
	echo "  -o  write to this file instead of signing the image in place"
	echo "  -v  verify against this certificate instead of signing, and print"
	echo "      the commands that install it on a device"
	exit 1
}

# The certificate an image was verified against is the one the device has to
# trust, so print how to install and bind it there.
dut_commands() {
	local ca="$1"
	local name subject

	name="$(basename "$ca")"
	name="${name%.*}"
	subject="$(openssl x509 -in "$ca" -noout -subject 2>/dev/null)"

	cat <<EOT

To make a device require images signed under $ca${subject:+ ($subject)},
install it:

  dmcli do "Device.Security.AddCABundle()" \\
  	Name=$name Bundle="\$(cat $ca)"

then bind the certificate the returned bundle references:

  dmcli get Device.Security.CABundle.1.CACertificates
  dmcli set Device.DeviceInfo.X_IOWRT_EU_FirmwareSecurity.Certificate Device.Security.Certificate.3

The quotes around the command name matter, the shell would otherwise choke on
the parentheses, and X_IOWRT_EU_ is only the default vendor prefix.
EOT
}

# What fwbank runs: read the footer, check the total before any crypto, then
# verify the detached signature over the image body.
verify() {
	local image="$1" ca="$2"
	local total fw cms cms_file rc

	[ -f "$image" ] || { echo "$image is not a regular file" >&2; return 1; }

	total="$(ls -l "$image" | awk '{print $5}')"
	[ -n "$total" ] || {
		echo "cannot read the size of $image" >&2
		return 1
	}

	set -- $(tail -c 8 "$image" | hexdump -v -e '" 0x" 4/1 "%02x"')
	[ $# -eq 2 ] && [ ${#2} -eq 10 ] || {
		echo "$image is not a signed image" >&2
		return 1
	}

	fw=$(($1))
	cms=$(($2))

	[ $((fw + cms + 8)) -eq "$total" ] || {
		echo "$image is not a signed image" >&2
		return 1
	}

	# The device pipes the signature in and reads the body from a process
	# substitution; here it is the other way round, because /bin/sh on a
	# build host may be dash, which has no process substitution.
	cms_file="$(mktemp)"
	dd if="$image" iflag=skip_bytes,count_bytes skip="$fw" count="$cms" bs=4096 2>/dev/null > "$cms_file"

	# -purpose any: firmware signers carry the code signing EKU.
	# -no_check_time: the device cannot check validity dates before NTP.
	# -verify_retcode: make the exit status carry the signature check.
	# Kept inside an if, so -e does not abort before the cleanup below.
	if dd if="$image" iflag=count_bytes count="$fw" bs=4096 2>/dev/null |
		openssl cms -verify -binary -inform DER -in "$cms_file" \
			-content /dev/stdin -CAfile "$ca" -purpose any -no_check_time \
			-verify_retcode -out /dev/null; then
		rc=0
	else
		rc=1
	fi

	rm -f "$cms_file"

	if [ "$rc" -eq 0 ]; then
		echo "$image verifies against $ca (image $fw bytes, signature $cms bytes)"
		dut_commands "$ca"
	fi

	return "$rc"
}

while getopts ":i:c:k:o:v:" opt; do
	case $opt in
		i ) image=$OPTARG;;
		c ) cert=$OPTARG;;
		k ) key=$OPTARG;;
		o ) output=$OPTARG;;
		v ) ca=$OPTARG;;
		* ) usage;;
	esac
done

[ -n "$image" ] || usage

if [ -n "$ca" ]; then
	[ -z "$cert" ] && [ -z "$key" ] && [ -z "$output" ] || usage
else
	[ -n "$cert" ] && [ -n "$key" ] || usage
fi

for f in "$image" ${cert:+"$cert"} ${key:+"$key"} ${ca:+"$ca"}; do
	[ -r "$f" ] || { echo "ERROR: cannot read $f" >&2; exit 1; }
done

if [ -n "$ca" ]; then
	verify "$image" "$ca"
	exit $?
fi

if [ -n "$output" ]; then
	cp "$image" "$output"
else
	output=$image
fi

sig="$output.cms"

# shellcheck disable=SC2086
openssl cms -sign -binary -in "$image" -signer "$cert" -inkey "$key" \
	-outform DER -out "$sig"

fw_size=$(ls -l "$image" | awk '{print $5}')
cms_size=$(ls -l "$sig" | awk '{print $5}')

if [ -z "$fw_size" ] || [ -z "$cms_size" ]; then
	echo "ERROR: cannot read the size of $image or $sig" >&2
	exit 1
fi

if [ "$fw_size" -gt $((0xffffffff)) ] || [ "$cms_size" -gt $((0xffffffff)) ]; then
	echo "ERROR: image or signature does not fit a 32-bit size record" >&2
	exit 1
fi

cat "$sig" >> "$output"
{ be32 "$fw_size"; be32 "$cms_size"; } >> "$output"
rm -f "$sig"

echo "Signed $output (image $fw_size bytes, signature $cms_size bytes)"
echo "Run '$(basename "$0") -i $output -v <ca.pem>' to check it and print the device commands."
