#!/bin/bash
# Shared configuration, runtime state, event handling, and UART MUX access.

# Platform hardware parameters for SMBus byte-data selector access.
SOL_CPLD_I2C_BUS="8"
SOL_CPLD_I2C_ADDR="0x21"
SOL_CPLD_UART_MUX_REG="0x03"

export LC_ALL=C
umask 077
SOL_RUN=${SOL_UART_RUN_DIR:-/run/sol-uart-auto-switcher}
# shellcheck disable=SC2034 # Public setting consumed by the sourcing CLI.
SOL_CONFIG=${SOL_UART_CONFIG:-/var/lib/sol-uart-auto-switcher/config.json}
SOL_SAVED=${SOL_UART_SAVED_MUX:-/var/lib/uart_mux_value}
# shellcheck disable=SC2034 # Public setting consumed by the sourcing CLI.
SOL_LIB=${SOL_UART_LIBDIR:-/usr/libexec/sol-uart-auto-switcher}
SOL_DEFAULT=${SOL_UART_DEFAULT:-/usr/share/sol-uart-auto-switcher/default-config.json}
SOL_FB=${SOL_UART_FB_FUNCTIONS:-/usr/libexec/fb-common-functions}
SOL_STATE=$SOL_RUN/status.json
# shellcheck disable=SC2034 # Public setting consumed by the sourcing CLI.
SOL_SERVICE=sol-uart-auto-switcher.service
SOL_POST_PATH=/xyz/openbmc_project/state/boot/raw0
SOL_POST_IFACE=xyz.openbmc_project.State.Boot.Raw
SOL_HOST_PATH=/xyz/openbmc_project/state/host0
SOL_HOST_IFACE=xyz.openbmc_project.State.Host
SOL_HOST_SERVICE=xyz.openbmc_project.State.Host0
SOL_BUILTIN='{"AutoEnabled":true,"RestoreEnabled":false,"BootUart":1,"TargetPostcode":"0x80FC390000000001"}'

sol_log() {
    local priority
    case "$1" in ERROR) priority=err ;; WARNING) priority=warning ;; *) priority=info ;; esac
    printf '%s: %s\n' "$1" "$2" >&2
    # Record CLI and service messages under one journal tag.
    # Continue reset control if journal delivery fails.
    (printf '%s: %s\n' "$1" "$2" | timeout -k 1 1 systemd-cat -t sol-uart-auto-switcher -p "$priority") 2>/dev/null || :
}
sol_valid_post() { [[ $1 =~ ^0[xX][0-9a-fA-F]{16}$ ]]; }
sol_valid_boot_uart() { [[ $1 =~ ^[0-5]$ ]]; }

# Create a private runtime directory and reject a symlink at its root.
sol_setup() {
    [[ ! -L $SOL_RUN ]] || return 1
    mkdir -p "$SOL_RUN" || return 1
    chmod 0700 "$SOL_RUN" || return 1
}

# Caller holds state.lock. Replacement is atomic for lock-free status readers.
sol_edit() {
    local temp
    temp=$(mktemp "$SOL_RUN/.status.XXXXXX") || return 1
    if jq "$@" "$SOL_STATE" > "$temp" && mv -f "$temp" "$SOL_STATE"; then
        return 0
    fi
    rm -f "$temp"
    return 1
}

sol_lock() {
    sol_setup || return 1
    exec 9>"$SOL_RUN/state.lock" || return 1
    flock -w 8 9 || { exec 9>&-; return 1; }
    if [[ ! -s $SOL_STATE ]]; then
        local initial
        initial=$(mktemp "$SOL_RUN/.initial.XXXXXX") || return 1
        printf '%s\n' '{"OperationState":"Initializing","Step":"NotApplied","Ready":false,"Generation":0,"Epoch":0,"ActivePolicy":"none","Requested":null,"LastCompleted":null,"EffectivePostcode":"0x80FC390000000001","PostcodeSource":"default","EffectiveBootUart":1,"BootUartSource":"default","BootRouteCompleted":false,"PowerGood":"unknown","WarmReset":"unknown","PorReset":"unknown","ResetStateSource":"ControlHooks","HostState":"Unknown","HostStateCheck":"Unknown","MonitorState":"Stopped","DesiredMux":null,"EffectiveMux":null,"MuxVerified":false,"LastError":null,"LastOperationError":null,"AutoPhase":"Inactive","BootEvidenceSerial":0,"BiosPostComplete":"unknown","BiosPostCompleteSource":"unknown","BiosPostCompleteValid":false,"BiosCompleteArmed":false,"BiosInitialAllowed":true,"BiosInitialObserved":false,"BiosEdgeObserved":false,"BiosStageSeen":false,"LastSwitchReason":null}' > "$initial" || return 1
        mv -f "$initial" "$SOL_STATE" || return 1
    elif ! jq -e 'has("BootEvidenceSerial")' "$SOL_STATE" >/dev/null; then
        # An older runtime snapshot has no trustworthy BIOS observation.
        sol_edit '.BootEvidenceSerial=0 | .BiosPostComplete="unknown" |
            .BiosPostCompleteSource="unknown" | .BiosPostCompleteValid=false |
            .BiosCompleteArmed=false | .BiosInitialAllowed=false |
            .BiosInitialObserved=false | .BiosEdgeObserved=false |
            .BiosStageSeen=false | .LastSwitchReason=null' || return 1
    fi
    if ! jq -e 'has("EffectiveBootUart") and has("BootUartSource") and
        has("BootRouteCompleted")' "$SOL_STATE" >/dev/null; then
        # Runtime migration does not rewrite the persistent configuration.
        sol_edit '.EffectiveBootUart //= 1 | .BootUartSource //= "default" |
            .BootRouteCompleted //= false' || return 1
    fi
}
sol_unlock() { flock -u 9; exec 9>&-; }

# Parse JSON as data and validate supported keys and mutually exclusive modes.
# shellcheck disable=SC2034 # Configuration and per-field source values are caller outputs.
sol_load_config() {
    local file=$1 text
    SOL_CONFIG_SOURCE=user
    SOL_BOOT_UART_SOURCE=user
    if [[ ! -e $file ]]; then
        text=$SOL_BUILTIN
        SOL_CONFIG_SOURCE=default
        SOL_BOOT_UART_SOURCE=default
        if [[ -r $SOL_DEFAULT ]]; then text=$(cat "$SOL_DEFAULT"); fi
    else
        text=$(cat "$file") || return 1
    fi
    if ! jq -se 'length==1 and (.[0] | type=="object" and
        ((keys - ["AutoEnabled","RestoreEnabled","BootUart","TargetPostcode"])|length==0) and
        (.AutoEnabled|type=="boolean") and (.RestoreEnabled|type=="boolean") and
        ( (.AutoEnabled and .RestoreEnabled) | not ))' <<< "$text" >/dev/null 2>&1; then
        sol_log WARNING "Invalid/conflicting configuration in $file; using complete built-in defaults"
        text=$SOL_BUILTIN
        SOL_CONFIG_SOURCE=default-fallback
        SOL_BOOT_UART_SOURCE=default-fallback
    fi
    SOL_POST=$(jq -r '.TargetPostcode // "" | if type=="string" then . else "" end' <<< "$text")
    if ! sol_valid_post "$SOL_POST"; then
        sol_log WARNING "Invalid TargetPostcode in $file: $(jq -c '.TargetPostcode' <<< "$text"); expected 0x plus 16 hexadecimal digits; using default 0x80FC390000000001"
        SOL_POST=0x80FC390000000001
        SOL_CONFIG_SOURCE=default-fallback
    fi
    local hex=${SOL_POST:2}
    SOL_POST="0x${hex^^}"
    if ! jq -e 'has("BootUart")' <<< "$text" >/dev/null; then
        # Legacy settings retain their mode and target; only the new field defaults.
        SOL_BOOT_UART=1
        SOL_BOOT_UART_SOURCE=default
    elif ! jq -e '.BootUart | type=="number" and .>=0 and .<=5 and floor==.' <<< "$text" >/dev/null 2>&1; then
        sol_log WARNING "Invalid BootUart in $file: $(jq -c '.BootUart' <<< "$text"); expected an integer from 0 to 5; using default 1"
        SOL_BOOT_UART=1
        SOL_BOOT_UART_SOURCE=default-fallback
    else
        SOL_BOOT_UART=$(jq -r '.BootUart' <<< "$text")
    fi
    SOL_CANDIDATE=$(jq -c --arg p "$SOL_POST" --argjson b "$SOL_BOOT_UART" \
        '.TargetPostcode=$p | .BootUart=$b' <<< "$text")
}

sol_mode() {
    jq -r 'if .AutoEnabled then "auto" elif .RestoreEnabled then "restore" else "off" end' <<< "$1"
}

# Avoid interpreting transport errors or unexpected output as power-off.
sol_read_power() {
    local result
    result=$(timeout -k 1 2 bash -c "source \"\$1\"; get_gpio wALL_POWER_OK" _ "$SOL_FB" 2>/dev/null) || return 1
    [[ $result == 0 || $result == 1 ]] || return 1
    printf '%s\n' "$result"
}

sol_read_mux() {
    local value
    value=$(timeout -k 1 2 i2cget -y "$SOL_CPLD_I2C_BUS" "$SOL_CPLD_I2C_ADDR" \
        "$SOL_CPLD_UART_MUX_REG" b 2>/dev/null) || return 1
    [[ $value =~ ^0[xX][0-9a-fA-F]{2}$ ]] || return 1
    printf '%d\n' "$((value))"
}

# Write and verify the selector while the caller holds state.lock.
# Access only the configured address and respect device-driver ownership.
sol_write_mux() {
    local wanted=$1 reason=$2 actual
    sol_edit --argjson n "$wanted" ".DesiredMux=\$n | .MuxVerified=false" || return 1
    if ! timeout -k 1 2 i2cset -y "$SOL_CPLD_I2C_BUS" "$SOL_CPLD_I2C_ADDR" \
        "$SOL_CPLD_UART_MUX_REG" "$wanted" b; then
        sol_edit '.LastError="MuxWriteFailed"' || :
        sol_log ERROR "MUX write failed: selector=$wanted reason=$reason"
        return 1
    fi
    if ! actual=$(sol_read_mux) || [[ $actual != "$wanted" ]]; then
        sol_edit '.EffectiveMux=null | .LastError="MuxReadbackFailed"' || :
        sol_log ERROR "MUX readback failed/mismatch: selector=$wanted reason=$reason"
        return 1
    fi
    sol_edit --argjson n "$actual" --arg why "$reason" ".EffectiveMux=\$n | .MuxVerified=true | .LastError=null | .LastSwitchReason=\$why" || return 1
    sol_log INFO "UART selector=$actual reason=$reason"
}

# Reset and power-loss paths use the value installed by the current transaction.
# Reset preparation and power loss force a fresh write/readback.
sol_select_boot_uart_locked() {
    local reason=$1 force=${2:-no} boot_uart
    boot_uart=$(jq -r '.EffectiveBootUart // 1' "$SOL_STATE") || return 1
    sol_valid_boot_uart "$boot_uart" || return 1
    if [[ $force == yes ]] || ! jq -e --argjson b "$boot_uart" '.EffectiveMux==$b and .MuxVerified==true' "$SOL_STATE" >/dev/null; then
        sol_write_mux "$boot_uart" "$reason" || return 1
    fi
}

sol_restore_value() {
    local v=0
    if [[ -r $SOL_SAVED ]]; then
        v=$(cat "$SOL_SAVED") || return 1
        v=${v//[[:space:]]/}
    fi
    if [[ ! $v =~ ^[0-5]$ ]]; then
        sol_log WARNING "Invalid saved UART selector; using 0"
        v=0
    fi
    printf '%s\n' "$v"
}

# Save explicit user settings by synchronizing a temporary file, renaming it,
# and synchronizing the result before reporting completion.
sol_save() {
    local path=$1 content=$2 parent temp
    parent=$(dirname "$path")
    mkdir -p "$parent" || return 1
    [[ ! -L $path ]] || return 1
    temp=$(mktemp "$parent/.sol-uart.XXXXXX") || return 1
    if ! printf '%s\n' "$content" > "$temp" || ! sync; then
        rm -f "$temp"; return 1
    fi
    if ! mv -f "$temp" "$path"; then rm -f "$temp"; return 1; fi
    sync
}

# Caller holds state.lock. New host resets invalidate completed-boot evidence,
# but an already observed low level can still arm a subsequent rising edge.
sol_invalidate_boot_locked() {
    sol_edit '.BootEvidenceSerial+=1 | .BiosStageSeen=false | .BootRouteCompleted=false |
        .BiosPostCompleteValid=false | .BiosInitialAllowed=false |
        .BiosCompleteArmed=(.BiosPostComplete=="0")'
}

# Return independent platform completion evidence, never a substitute target.
sol_boot_reason_locked() {
    jq -r 'if .BiosStageSeen==true then "live-bios-postcode"
        elif .BiosPostComplete=="1" and .BiosPostCompleteValid==true then
            if .BiosPostCompleteSource=="INIT_HIGH" then "bios-post-complete-initial"
            else "bios-post-complete" end
        else empty end' "$SOL_STATE"
}

# All completion sources use the same power/reset checks and hardware writer.
# A configuration transaction may explicitly reconcile before publishing Ready.
sol_select_uart0_locked() {
    local reason=$1 during_apply=${2:-no} power
    jq -e --arg apply "$during_apply" '
        ((.ActivePolicy=="auto" and .OperationState=="Ready") or
         ($apply=="yes" and .OperationState=="Switching" and .Requested.AutoEnabled==true)) and
        .WarmReset=="released" and .PorReset=="released"' "$SOL_STATE" >/dev/null || return 0
    if ! power=$(sol_read_power); then
        sol_edit '.PowerGood="unknown" | .Epoch+=1 | .LastError="PowerGoodUnavailable"' || :
        return 1
    fi
    if [[ $power != 1 ]]; then
        sol_invalidate_boot_locked || return 1
        sol_edit '.PowerGood="0" | .Epoch+=1 | .AutoPhase="ResetOrPowerOff"' || return 1
        sol_select_boot_uart_locked "power-off-at-completion" || return 1
        return 0
    fi
    sol_edit '.PowerGood="1" | if .LastError=="PowerGoodUnavailable" then .LastError=null else . end' || return 1
    if ! jq -e '.EffectiveMux==0 and .MuxVerified==true' "$SOL_STATE" >/dev/null; then
        sol_write_mux 0 "$reason" || return 1
    fi
    # BootUart=0 already selects UART0; only live evidence completes the phase.
    sol_edit --arg why "$reason" ".AutoPhase=\"Uart0Selected\" |
        .BootRouteCompleted=true | .LastSwitchReason=\$why"
}

sol_reconcile_boot_locked() {
    local reason
    reason=$(sol_boot_reason_locked) || return 1
    [[ -n $reason ]] || return 0
    sol_select_uart0_locked "$reason" "${1:-no}"
}

# Keep GPIO observations across mode changes. Initial levels are accepted once
# per BMC runtime; an initial snapshot cannot overwrite an observed edge.
# A high level received during an active reset is never replayed on release.
sol_bios_event() {
    local event=$1 serial rc=0
    case "$event" in RISING|FALLING|INIT_HIGH|INIT_LOW) ;; *) return 2 ;; esac
    serial=$(jq -r '.BootEvidenceSerial // 0' "$SOL_STATE" 2>/dev/null) || serial=0
    sol_lock || return 1
    if [[ $(jq -r '.BootEvidenceSerial' "$SOL_STATE") != "$serial" ]]; then
        sol_unlock; return 0
    fi
    if [[ $event == INIT_* ]] && jq -e '.BiosInitialObserved or .BiosEdgeObserved' "$SOL_STATE" >/dev/null; then
        sol_unlock; return 0
    fi
    case "$event" in
        INIT_LOW|FALLING)
            sol_edit --arg e "$event" ".BiosPostComplete=\"0\" |
                .BiosPostCompleteSource=\$e | .BiosPostCompleteValid=false |
                .BiosCompleteArmed=true" || rc=1 ;;
        INIT_HIGH|RISING)
            sol_edit --arg e "$event" "
                .BiosPostComplete=\"1\" | .BiosPostCompleteSource=\$e |
                .BiosPostCompleteValid=(
                    (.BiosPostCompleteValid or .BiosInitialAllowed or .BiosCompleteArmed) and
                    ((.WarmReset==\"released\" and .PorReset==\"released\") or
                     (.BootEvidenceSerial==0 and
                      .WarmReset!=\"preparing\" and .WarmReset!=\"asserted\" and
                      .PorReset!=\"preparing\" and .PorReset!=\"asserted\"))) |
                .BiosCompleteArmed=false" || rc=1 ;;
    esac
    if [[ $event == INIT_* ]]; then
        sol_edit '.BiosInitialObserved=true' || rc=1
    else
        sol_edit '.BiosEdgeObserved=true' || rc=1
    fi
    [[ $rc != 0 ]] || sol_reconcile_boot_locked || rc=1
    sol_unlock
    return "$rc"
}

# Power notifications and reset-control evidence share the route lock.
# Epoch changes cancel pending POST work; boot evidence survives mode changes
# but never an observed reset boundary or power loss.
sol_event() {
    local kind=$1 value=$2 field rc=0 old
    sol_lock || return 1
    case "$kind" in
        power)
            case "$value" in
                RISING|INIT_HIGH|1) value=1 ;;
                FALLING|INIT_LOW|0) value=0 ;;
                *) sol_unlock; return 2 ;;
            esac
            old=$(jq -r '.PowerGood' "$SOL_STATE")
            if [[ $value == 0 && $old != 0 ]]; then sol_invalidate_boot_locked || rc=1; fi
            sol_edit --arg v "$value" "if .PowerGood!=\$v or \$v==\"0\" then .Epoch+=1 else . end |
                .PowerGood=\$v | if \$v==\"0\" then .AutoPhase=\"PowerOff\" else . end" || rc=1
            ;;
        warm|por)
            case "$kind" in warm) field=WarmReset ;; por) field=PorReset ;; esac
            case "$value" in preparing|asserted|released|unknown) ;; *) sol_unlock; return 2 ;; esac
            old=$(jq -r --arg k "$field" '.[$k]' "$SOL_STATE")
            if [[ $value == preparing || $value == unknown ]] ||
                [[ $value == asserted && $old != preparing && $old != asserted ]]; then
                sol_invalidate_boot_locked || rc=1
            fi
            sol_edit --arg k "$field" --arg v "$value" ".[\$k]=\$v | .Epoch+=1" || rc=1
            ;;
        *) sol_unlock; return 2 ;;
    esac
    if [[ $rc == 0 ]] && jq -e '.ActivePolicy=="auto" or
        (.OperationState=="Switching" and .Requested.AutoEnabled==true)' "$SOL_STATE" >/dev/null; then
        if [[ $kind == power && $value == 0 ]] || [[ $kind != power && $value != released ]]; then
            sol_edit '.AutoPhase="ResetOrPowerOff"' || rc=1
            if [[ $value == asserted ]]; then
                sol_select_boot_uart_locked "$kind:$value" || rc=1
            else
                sol_select_boot_uart_locked "$kind:$value" yes || rc=1
            fi
        else
            sol_edit '.AutoPhase=(
                if .PowerGood!="1" or .WarmReset!="released" or .PorReset!="released"
                then "ResetOrPowerOff"
                elif .EffectiveMux==0 and .MuxVerified==true and
                    (.EffectiveBootUart!=0 or .BootRouteCompleted==true) then "Uart0Selected"
                else "WaitingForBootProgress" end)' || rc=1
            # High/released notifications may reconcile already valid evidence,
            # but they cannot recreate evidence invalidated by a reset.
            [[ $rc != 0 ]] || sol_reconcile_boot_locked || rc=1
        fi
    fi
    sol_unlock
    return "$rc"
}

# Snapshot receipt context before taking the lock; a reset that wins the lock
# makes the pending event ineligible even if reset control has since released.
sol_capture_post() {
    local code=$1 kind=${2:-target} power serial
    case "$kind" in
        target) sol_valid_post "$code" || return 2 ;;
        bios) [[ $code =~ ^0x[0-9A-F]{18}$ ]] || return 2 ;;
        *) return 2 ;;
    esac
    serial=$(jq -r '.BootEvidenceSerial // 0' "$SOL_STATE" 2>/dev/null) || return 1
    sol_lock || return 1
    if ! jq -e --arg c "$code" --arg k "$kind" --argjson s "$serial" '
        .BootEvidenceSerial==$s and .Requested.AutoEnabled==true and
        ($k=="bios" or .EffectivePostcode==$c) and
        (.OperationState=="Ready" or .OperationState=="Switching") and
        .WarmReset=="released" and .PorReset=="released"' "$SOL_STATE" >/dev/null; then
        sol_unlock; return 0
    fi
    # A BIOS burst only needs its first usable event. Reset hooks clear the
    # evidence before a new boot; the monitor still reconciles the power input.
    if [[ $kind == bios ]] && jq -e '.BiosStageSeen==true and
        .EffectiveMux==0 and .MuxVerified==true and .OperationState=="Ready"' "$SOL_STATE" >/dev/null; then
        sol_unlock; return 0
    fi
    if ! power=$(sol_read_power); then
        sol_edit '.PowerGood="unknown" | .Epoch+=1 | .LastError="PowerGoodUnavailable"' || :
        sol_unlock; return 1
    fi
    sol_edit --arg p "$power" "if .PowerGood!=\$p then .Epoch+=1 else . end | .PowerGood=\$p" || { sol_unlock; return 1; }
    if [[ $power == 1 ]]; then
        if [[ $kind == bios ]]; then sol_edit '.BiosStageSeen=true' || { sol_unlock; return 1; }; fi
        jq -r '[.Generation,.Epoch]|@tsv' "$SOL_STATE"
    else
        sol_invalidate_boot_locked || :
        if jq -e '.ActivePolicy=="auto"' "$SOL_STATE" >/dev/null; then
            sol_edit '.AutoPhase="ResetOrPowerOff"' || :
            sol_select_boot_uart_locked "power-off-at-post-receipt" yes || :
        fi
    fi
    sol_unlock
}

# A target and a BIOS-stage event have distinct reasons but identical guards.
sol_post() {
    local code=$1 generation=$2 epoch=$3 kind=${4:-target} rc=0 reason
    case "$kind" in target) reason=live-target-postcode ;; bios) reason=live-bios-postcode ;; *) return 2 ;; esac
    sol_lock || return 1
    if jq -e --arg c "$code" --arg k "$kind" --argjson g "$generation" --argjson e "$epoch" '
        .ActivePolicy=="auto" and .OperationState=="Ready" and
        .Generation==$g and .Epoch==$e and
        (($k=="target" and .EffectivePostcode==$c) or ($k=="bios" and .BiosStageSeen==true)) and
        .PowerGood=="1" and .WarmReset=="released" and .PorReset=="released"' "$SOL_STATE" >/dev/null; then
        sol_select_uart0_locked "$reason" || rc=1
    fi
    sol_unlock
    return "$rc"
}

# Convert busctl JSON into tab-separated POST, host-state, and readiness events.
# Run in a child shell because exec replaces that shell with the jq parser.
sol_parse_events() {
    exec jq --unbuffered -nr --arg probe "$1" \
        --arg post_path "$SOL_POST_PATH" --arg post_iface "$SOL_POST_IFACE" \
        --arg host_path "$SOL_HOST_PATH" --arg host_iface "$SOL_HOST_IFACE" \
        --arg host_service "$SOL_HOST_SERVICE" '
        # Keep target and BIOS-stage events distinct; secondary is never concatenated.
        def hexbytes:
            "0123456789ABCDEF" as $d |
            map(. as $b | ($b/16|floor) as $h | ($b%16) as $l |
                $d[$h:$h+1] + $d[$l:$l+1]) | join("") | "0x" + .;
        inputs |
        if .type=="method_call" and .interface=="org.freedesktop.DBus" and
            .member=="GetNameOwner" and .payload.data[0]==$probe then
            "ready\t" + $probe
        elif .type=="signal" and .interface=="org.freedesktop.DBus.Properties" and
            .member=="PropertiesChanged" and .payload.type=="sa{sv}as" then
            if .path==$post_path and .payload.data[0]==$post_iface then
                .payload.data[1].Value |
                select(.type=="(ayay)") | .data |
                select(type=="array" and length==2 and all(.[]; type=="array")) | .[0] |
                select(type=="array" and (length==8 or length==9) and
                    all(.[]; type=="number" and .>=0 and .<=255 and floor==.)) |
                (if length==8 then "post\t" else "bios\t" end) + hexbytes
            elif .path==$host_path and .payload.data[0]==$host_iface then
                .payload.data[1].CurrentHostState |
                select(.type=="s" and (.data|type)=="string") | "host\t" + .data
            else empty end
        elif .type=="signal" and .interface=="org.freedesktop.DBus" and
            .member=="NameOwnerChanged" and .payload.data[0]==$host_service then
            "host\tUnknown"
        else empty end
    '
}
