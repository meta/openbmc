#!/usr/bin/env python3
import sys
import argparse
import subprocess
import ipaddress
from pathlib import Path

FILE_PATH = Path('/mnt/data/eth0.4092.ipv6')
IFACE = 'eth0.4092'
TABLE_ID = '4092'

def run_cmd(cmd: str, ignore_error=False) -> subprocess.CompletedProcess:
    res = subprocess.run(cmd, shell=True, text=True, capture_output=True)
    if not ignore_error and res.returncode != 0:
        print(f"Command failed: {cmd}\nError: {res.stderr.strip()}", file=sys.stderr)
    return res

def clear_network():
    """Flush IPv6 addresses and policy routing rules for the interface."""
    # Flush all IP (without modifying systemd-networkd, keeping DHCP disabled)
    run_cmd(f"ip -6 addr flush dev {IFACE}", ignore_error=True)
    # Flush policy routing table and rules (ignore errors if non-existent)
    run_cmd(f"ip -6 route flush table {TABLE_ID}", ignore_error=True)
    while run_cmd(f"ip -6 rule del table {TABLE_ID}", ignore_error=True).returncode == 0:
        pass  # Loop delete until all rules for this table are removed

def apply_network(ip_str: str):
    """Apply IPv6 address and configure policy routing rules."""
    clear_network()
    
    # 1. Add IPv6 address
    res = run_cmd(f"ip -6 addr add {ip_str}/64 dev {IFACE}")
    if res.returncode != 0:
        sys.exit(res.returncode)
        
    # 2. Add policy rule (lookup TABLE_ID for traffic originating from this IP)
    run_cmd(f"ip -6 rule add from {ip_str} table {TABLE_ID}")
    # 3. Add default route pointing to the interface in TABLE_ID
    run_cmd(f"ip -6 route add default dev {IFACE} table {TABLE_ID}")

def cmd_set(args):
    try:
        ipaddress.IPv6Address(args.ipv6)
    except ipaddress.AddressValueError:
        print(f"Error: '{args.ipv6}' is not a valid IPv6 address.", file=sys.stderr)
        sys.exit(1)

    FILE_PATH.parent.mkdir(parents=True, exist_ok=True)
    FILE_PATH.write_text(f"{args.ipv6}\n")
    print(f"Saved {args.ipv6} to {FILE_PATH}")

    apply_network(args.ipv6)
    print(f"Successfully applied {args.ipv6} and policy routes to {IFACE}")

def cmd_show(args):
    print(f"=== Stored in File ({FILE_PATH}) ===")
    if FILE_PATH.exists():
        print(FILE_PATH.read_text().strip())
    else:
        print("<File not found or empty>")

    print(f"\n=== Currently applied on {IFACE} ===")
    res = run_cmd(f"ip -6 addr show dev {IFACE} scope link")
    ips = [line.strip().split()[1] for line in res.stdout.splitlines() if 'inet6' in line]
    if ips:
        for ip in ips:
            print(ip)
    else:
        print("<No global IPv6 found>")

def cmd_erase(args):
    if FILE_PATH.exists():
        FILE_PATH.unlink()
        print(f"Erased file {FILE_PATH}")

    clear_network()
    print(f"Flushed IPv6 addresses and policy routes from {IFACE}.")

def cmd_boot(args):
    """Boot initialization routine called by systemd."""
    if not FILE_PATH.exists():
        print(f"No configuration file found at {FILE_PATH}. Skipping.")
        sys.exit(0)
        
    ip_str = FILE_PATH.read_text().strip()
    if not ip_str:
        print("Configuration file is empty. Skipping.")
        sys.exit(0)
        
    print(f"Boot initializing: Applying {ip_str} to {IFACE}")
    apply_network(ip_str)

def main():
    parser = argparse.ArgumentParser(description="BMC eth0.4092 IPv6 Management Tool")
    subparsers = parser.add_subparsers(dest="command", required=True)

    parser_set = subparsers.add_parser('set', help="Set IPv6 address")
    parser_set.add_argument('ipv6', type=str, help="The IPv6 address (e.g., 2001:db8::1)")
    
    subparsers.add_parser('show', help="Show current IPv6 addresses")
    subparsers.add_parser('erase', help="Erase IPv6 address")
    subparsers.add_parser('boot', help="Initialize network on boot (used by systemd)")

    args = parser.parse_args()
    globals()[f"cmd_{args.command}"](args)

if __name__ == '__main__':
    main()