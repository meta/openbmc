FILESEXTRAPATHS:prepend := "${THISDIR}/files:"
FW_VER_REGEX = "\\d\\d(\\d+)\\.(\\d+)[\\.-](\\d+)(-.*)?"
EXTRA_OEMESON:append = " -Dfw-ver-regex='${FW_VER_REGEX}'"
EXTRA_OEMESON:append = " -Dmatches-map=1,2,3,0,0,0"

SRC_URI:append = " \
    file://0001-Hack-Disable-SEL-Handler-as-a-test.patch \
    file://0002-user_channel-add-option-to-not-build-the-user-comman.patch \
"

# Don't build the IPMI user commands (T299901875). The managed host reaches
# ipmid without a session, over KCS or SSIF or through a BIC over IPMB, and
# ipmid runs session-less requests with Administrator privilege, so Set User
# Name, Set User Password and Set User Access let root on the host manage BMC
# accounts. Current images start with an empty IPMI user table, but /etc
# persists across upgrades, so root is still an IPMI user on BMCs upgraded
# from older images, and the host can change its password.
#
# The library's other commands go too: Get User Name, Get User Access,
# Get Channel Authentication Capabilities and Set/Get User Payload Access.
# Nothing else needs them: these images ship no RMCP+ (phosphor-no-ipmi-rmcp),
# and BMC accounts are managed over Redfish.
#
# 0002 adds a usercmds meson option (not upstream yet) that stops libusercmds
# from being built. ipmid loads every regular *.so* file in
# ${libdir}/ipmid-providers (HOST_IPMI_LIB_PATH), so the library must not be
# installed there. Drop it from the provider lists too, or the symlink step
# fails on the missing file.
PACKAGECONFIG[usercmds] = "-Dusercmds=enabled,-Dusercmds=disabled"
PACKAGECONFIG:remove = "usercmds"
HOSTIPMI_PROVIDER_LIBRARY:remove = "libusercmds.so"
NETIPMI_PROVIDER_LIBRARY:remove = "libusercmds.so"

# Fail the build if a provider this recipe installs still has the user
# commands, e.g. after something re-enables usercmds or upstream merges the
# commands into libipmi20.so, or if ipmid moves its provider directory.
# Providers from other recipes (fb-ipmi-oem, phosphor-ipmi-fru, ...) aren't
# checked.
check_ipmid_user_cmds() {
    grep -qF 'HOST_IPMI_LIB_PATH "${libdir}/ipmid-providers/"' ${B}/config.h || \
        bbfatal "HOST_IPMI_LIB_PATH in config.h isn't ${libdir}/ipmid-providers/; update check_ipmid_user_cmds (T299901875)"

    # The files ipmid's loadProviders() opens: regular files (not symlinks)
    # with .so in the name. Read both symbol tables: for a stripped library,
    # nm succeeds but prints nothing from .symtab, while .dynsym survives.
    syms=${T}/ipmid-provider-symbols
    for lib in $(find ${D}${libdir}/ipmid-providers -maxdepth 1 -type f -name '*.so*'); do
        name=$(basename "$lib")
        { ${NM} --defined-only "$lib" && ${NM} -D --defined-only "$lib"; } > $syms || \
            bbfatal "nm failed on ${libdir}/ipmid-providers/$name (T299901875)"
        [ -s $syms ] || \
            bbfatal "nm found no symbols in ${libdir}/ipmid-providers/$name (T299901875)"
        if grep -qE 'ipmiSetUser(Name|Password|Access)' $syms; then
            bbfatal "ipmid would load ${libdir}/ipmid-providers/$name, which has the IPMI user commands (T299901875)"
        fi
    done
    rm -f $syms
}
do_install[postfuncs] += "check_ipmid_user_cmds"
