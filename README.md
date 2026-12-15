# molecule-x86
A molecule-x86 project
## Built-in Commands

### Files and Directories
* `ls` — list files and directories
* `cd <dir>` — change directory (`cd ..` to go up, `cd` to go to root `/`)
* `pwd` — print working directory
* `mkdir <dir>` — create a new directory
* `rmdir <dir>` — remove an empty directory
* `touch <file>` — create an empty file
* `rm [-r] <directory>` — remove a file, directory recursively (`-r`)
* `cp <src> <dst>` — copy a file
* `mv <src> <dst>` — rename or move a file/directory
* `cat <file>` — print file contents
* `echo <text>` — print text (`echo text > file` to write text to a file)
* `edit <file>` — open full-screen text editor (`ESC` to save and exit)
* `grep <pattern> <path>` — search for matching text lines inside a file
* `df` — display filesystem node and storage space usage
### System, Storage and Network
* `lsblk` — list block devices (`hda`, `hdb`, `ram0`)
* `mount [dev]` — show mount status or mount `/dev/hda`
* `umount <dev>` — sync and unmount `/dev/hda`
* `setup` — install kernel and MBR bootloader to hard disk `hda`
* `sync` — flush filesystem buffer to disk
* `format` — wipe and reinitialize the filesystem
* `ping <host>` — network test (`127.0.0.1` loopback and PCI NIC check)
* `uname` — print kernel and architecture info
* `uptime` — print system uptime in ticks
* `clear` — clear the terminal screen
* `reboot` — reboot the system
* `help` — display available commands
* `netconfig [eth dhcp | eth <ip> [gw] | down]` — configure Ethernet `eth0`
