FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

# Fail the build if any patch applied to this recipe lacks a valid Upstream-Status
inherit fb-patch-status

# Drop this whole bbappend once the change is merged upstream.
SRC_URI:append = " \
    file://0001-network-wait-ipv6-ll-follow-NC-SI-MAC-changes.patch \
"

# The recipe change that goes with the patch: `ip monitor` needs iproute2.
RDEPENDS:${PN}:append = " iproute2-ip"
