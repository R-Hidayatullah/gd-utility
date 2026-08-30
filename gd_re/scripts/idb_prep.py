"""Batch-mode IDA script: wait for autoanalysis, pin the ida_mcp port into the
IDB netnode, enable plugin autostart, save, and exit.

Run as:  idat64 -c -A -SGD_MCP_PORT=<port>;idb_prep.py -o<out.i64> <binary>
(the port is passed via the GD_MCP_PORT environment variable instead, which is
simpler and survives IDA's script-arg quoting on Windows)
"""
import os
import ida_auto
import ida_netnode
import ida_pro
import ida_loader

NETNODE_CONFIG = "$ ida_mcp.config"
NETNODE_AUTOSTART = "$ ida_mcp.autostart"
ALT_PORT = 0

def main():
    ida_auto.auto_wait()

    port = int(os.environ.get("GD_MCP_PORT", "13338"))
    node = ida_netnode.netnode(NETNODE_CONFIG, 0, True)
    node.altset(ALT_PORT, port)
    node.altset(1, 2)              # persist host/port = on

    auto = ida_netnode.netnode(NETNODE_AUTOSTART, 0, True)
    auto.altset(0, 2)              # autostart = on

    print("[gd_re] pinned ida_mcp port -> %d" % port)
    ida_loader.save_database(ida_loader.get_path(ida_loader.PATH_TYPE_IDB), 0)
    ida_pro.qexit(0)

main()
