# Module 10: Administration I: users, permissions and packages

*About 120 minutes with the labs. Needs: the Ubuntu 24.04 VM (a throwaway one: these labs create and delete accounts and remove a package). Builds on modules [1](01-what-a-kernel-is.md) to [9](09-capabilities-seccomp-security.md).*

**Learning goals:**

- read `/etc/passwd`, `/etc/shadow` and `/etc/group`, and say what each field means
- create, lock, disable and delete accounts, and explain the `usermod -G` trap
- explain what `sudo` really checks, and add a safe, limited rule with `visudo`
- build a shared folder for a team with the set-group-ID bit, and add one exception with an ACL
- explain what a package is, how `apt` and `dpkg` differ, and why a downloaded package can be trusted
- tell `remove` from `purge`, and find which package owns a file
- explain why minibox's `tests/fetch-rootfs.sh` extracts the root filesystem as root

**Labels.** **[RAN]** means I ran it on Ubuntu 24.04.5, kernel 6.8.0-155-generic, x86-64, in the throwaway VM (1 CPU, 1 GB). User IDs, package versions and counts are specific to that VM and the day I ran them (24 December 2026).

**Safety labels.** Labs 1 and 6 only read (**Safe**). Labs 2 to 5, 7 and 8 **change the system**: they create and delete users and groups, write into `/etc/sudoers.d`, install and remove a package. They clean up after themselves. **A mistake in `sudoers` can lock the only admin out of `sudo`**, which is why the lab validates every file with `visudo -cf` first. Do these only in a VM.

---

## 1. The problem

A Linux machine is shared: by people, by services (a web server, a database), and by the installed software. Three questions follow:

1. **Who is who?** How does the system know which person or program is acting?
2. **Who may do what?** How can a team share files without giving everyone everything, and one person do one privileged thing without becoming root?
3. **What do we trust?** Software arrives from the internet. How can it be checked that it is the real one, and how is it removed cleanly?

Module 5 showed how the **kernel** checks permissions (owner, group, others, and root skipping the checks), and module 9 how root's power is split into capabilities. This module is about the **administrator's side**: the files and commands that define accounts, grant privileges and install software.

---

## 2. Accounts: users and groups

### Users are numbers

The kernel knows only **numbers**: a **user ID (UID)** and **group IDs (GIDs)** (module 3, 5, 9). Names are a convenience, kept in plain text files that programs such as `ls` and `id` consult.

| File | What it holds | Who can read it |
|---|---|---|
| `/etc/passwd` | one line per account | everyone (`-rw-r--r--`) |
| `/etc/shadow` | the password data and ageing rules | root and the `shadow` group (`-rw-r-----`) |
| `/etc/group` | one line per group, with its members | everyone |

**`/etc/passwd`** has seven fields separated by colons (`passwd(5)`): name, password, UID, GID, a free comment field (GECOS), home directory, login shell. Mine, from Lab 1:

```
ubuntu:x:1000:1000:Ubuntu:/home/ubuntu:/bin/bash
```

The `x` in the password field means that the real password data is in `/etc/shadow`. Why split? `/etc/passwd` must be readable by everyone (every program turns UIDs into names). Putting hashed passwords there would let anyone copy them and try to crack them offline. `shadow(5)` says the file "must not be readable by regular users if password security is to be maintained".

**`/etc/shadow`** has nine fields: login name, the **encrypted password** (a hash), date of last change, minimum age, maximum age, warning period, inactivity period, expiry date, and a reserved field. A password field that **begins with `!`** means the password is **locked**, and an `*` is not a valid hash, so no password can match it (`shadow(5)`: it does not call `*` "locked").

**`/etc/group`** has four fields: group name, an (almost never used) group password, GID, and a comma-separated list of members.

### System accounts and normal accounts

Not every account is a person. **System accounts** exist so that services can run with their own identity and few rights: `www-data` for web servers, `systemd-resolve` for DNS (module 7). The ranges are set in `/etc/login.defs`: `login.defs(5)` gives `UID_MIN` 1000 and `UID_MAX` 60000 as the default range for regular users, and `SYS_UID_MIN`/`SYS_UID_MAX` for system users. System accounts normally have the shell `/usr/sbin/nologin`, which "displays a message that an account is not available and exits non-zero" (`nologin(8)`). So nobody can log in as them, but processes can still run with their UID. In Lab 1, 30 of the 33 accounts on my VM have a `nologin` or `false` shell.

`nobody` (UID 65534) is the traditional "owns nothing, can do nothing" account. Module 9 showed it as the identity of a process whose user ID had no mapping.

### Groups

A user has one **primary group** (the GID in `/etc/passwd`) and any number of **supplementary groups** (from `/etc/group`). Files a user creates get that user's effective UID and primary GID (unless the folder says otherwise, below). Groups are how files get shared: put people in a group, give the group access to a folder.

`usermod` has a classic trap. **`-G` sets the supplementary groups to exactly the list given. Without `-a` it removes the user from every other supplementary group** (`usermod(8)`: `-a` adds, "use only with -G"). Lab 2 shows it happening.

### Locking and disabling

- `passwd -l` puts a `!` in front of the password hash: password logins stop working. The man page warns: "this does not disable the account" (`passwd(1)`), since ssh keys, `sudo -u` from another user and similar still work (Lab 3 shows `sudo -u bob` still working). To disable an account, set an expiry date in the past: `usermod --expiredate 1`.
- Changing the login shell to `nologin` blocks interactive logins and `su` (Lab 3).
- On cloud images such as this VM, the main user has `!` in the password field: **no password at all**. Login uses an ssh key and `sudo` works without a password (Lab 1, Lab 4).

### Approaches and trade-offs

- **Individual accounts versus a shared one.** Individual accounts give an audit trail ("who ran that?") and allow removing one person's access without touching the others. A shared "admin" account saves setup time and loses both.
- **Local files versus a directory service.** Accounts in `/etc/passwd` are simple and live on one machine. For many machines, organizations use central systems (LDAP, Active Directory and similar) and the same kernel interface sits underneath. I did not set one up; this is general knowledge.
- **Password versus key login.** Covered in module 12.

---

## 3. `sudo`: delegated privilege

`su` switches to another user (needs that user's password). **`sudo`** runs one command as another user (by default root), after checking a policy file, and normally asks for the **caller's** password. The policy is `/etc/sudoers`, plus every file in `/etc/sudoers.d` (`@includedir` in the file; files whose names contain `~` or `.` are skipped: `sudoers(5)`).

A rule has the form **`who where = (as_whom) what`** (`sudoers(5)`). For example:

```
%sudo   ALL=(ALL:ALL) ALL                   # members of group sudo: any host, as any user and group, any command
ubuntu  ALL=(ALL) NOPASSWD:ALL              # the cloud image's rule for the main user
bob     ALL=(root) NOPASSWD: /usr/bin/systemctl status ssh      # bob: exactly one command, as root, no password
```

`%` before a name means a group. `NOPASSWD:` removes the password prompt for that rule. `sudo -l` lists what the current user is allowed to do.

`Defaults env_reset` runs the command in a minimal environment, and `secure_path` replaces `PATH` with a fixed one, so a malicious `PATH` cannot make `sudo` run the wrong program (`sudoers(5)`). Ubuntu's file sets both (Lab 4).

### Why `visudo`

`sudoers` has its own syntax. **One syntax error in a file can make sudo refuse to work at all**, and if `sudo` is the only way to become root, nobody can get root any more. `visudo -c` checks a file without installing it, and `visudo` edits with a check on save. For files in `sudoers.d`, the safe routine is: write it somewhere else, check it with `visudo -cf FILE`, and only then install it with mode `0440` (Lab 4).

### Approaches and trade-offs

- **`NOPASSWD` for everything** (as on cloud images) is convenient and means that **anyone who gets hold of a session gets root**. A narrow rule (one command, one user) limits the damage.
- **Allowing a command with `sudo` can be as dangerous as allowing root** if the command can run other programs (an editor, `less`, a shell escape). A rule that names a command with fixed arguments, as in Lab 4, is much tighter than one that names a program with any arguments. (General security knowledge; I did not test an escape here.)
- **Least privilege** is module 9's principle applied by an administrator: give the smallest permission that does the job.

---

## 4. Sharing files: set-group-ID folders and ACLs

### The set-group-ID bit on a folder

Normally a new file belongs to its creator's primary group. In a team folder, that is a nuisance: files end up in `bob`'s own group and others in the team cannot write to them. **The set-group-ID bit on a directory** (shown as an `s` in the group execute position, mode `2775`) makes new files and subdirectories **inherit the folder's group**: `inode(7)`: "files created there inherit their group ID from the directory", and new subdirectories also get the bit. Lab 5 shows the difference.

### ACLs: one exception without a new group

The classic permission bits give exactly three audiences: owner, group, others. What if one extra person, who is in no group of the file, needs to read one file? A new group is one answer. An **access control list (ACL)** is the other way: a list of extra entries on a file. `acl(5)`: ACL permissions are "a superset of the permissions specified by the file permission bits." `setfacl -m u:carol:r file` adds a read entry for carol, and `getfacl file` shows the list. A `+` after the mode in `ls -l` means "this file has an ACL" (Lab 5).

An ACL has a **mask**: "the maximum access rights that can be granted" to the extra entries and the group, so a `chmod` that tightens the group bits also caps the ACL. A folder can also hold a **default ACL**, which new files inherit (`acl(5)`). I did not test the mask or default ACLs in a lab.

### Approaches and trade-offs

- **Groups versus ACLs.** Groups are simple and visible to every tool. ACLs are precise, but they hide: someone reading only `ls -l` can miss the `+`, and not all backup or copy tools preserve them (the second part is general knowledge; I did not test it).
- **A shared folder with a setgid group** is the standard pattern for teams.

---

## 5. Packages

### The problem and the idea

Installing software by copying files is fragile: every file and every library it needs must be found, and every file found again to remove it. A **package** is an archive of files plus **metadata**: name, version, a list of the other packages it needs (its **dependencies**), and scripts to run on install or removal. A **package manager** keeps a database of what is installed and which package owns every file.

On Ubuntu and Debian the package format is **`.deb`**, and there are two layers:

- **`dpkg`** is the low-level tool: it installs one `.deb` file and keeps the database. `dpkg(1)` calls itself "a medium-level tool to install, build, remove and manage Debian packages". It does not download anything and does not solve dependencies.
- **`apt`** (here `apt-get` and `apt-cache`) is the front end: it knows **repositories** (servers with indexes of packages), downloads packages, works out the dependencies, and calls `dpkg`. The `dpkg` page names apt "the primary and more user-friendly front-end".

### Repositories and trust

Which servers to use is configured in `/etc/apt/sources.list.d/`. Ubuntu 24.04 uses the **deb822** format, with fields `Types`, `URIs`, `Suites`, `Components` and `Signed-By` (`sources.list(5)`). In Lab 6, a source says: packages of type `deb`, from `http://archive.ubuntu.com/ubuntu`, for the suites `noble noble-updates noble-backports`, components `main universe restricted multiverse`, **signed by** `/usr/share/keyrings/ubuntu-archive-keyring.gpg`.

**Why is plain `http://` acceptable?** Because the files are **signed**. `apt-secure(8)`: apt does "signature checking of the Release file for all repositories". The `Release` file lists checksums of the package indexes, which in turn list checksums of the packages, and the `Release` file is signed with the archive's key. So any change on the way (by an attacker, a bad mirror) breaks a checksum or the signature. Repositories whose signature cannot be verified are refused by default. The trust is anchored in the **keyring file** on disk. (The chain of checksums is my summary of the page; I did not test a tampered repository.)

The fields mean: **Suites** are release channels (`noble` is the original release, `noble-updates` brings fixes, `noble-security` urgent security fixes, `noble-backports` newer versions of some software); **Components** are sections by licence and support level (I know that `main` is the supported core; the page I fetched only calls them "e.g. main restricted").

### Common commands

| Command | Does |
|---|---|
| `apt-get update` | refreshes the package indexes from the repositories (`apt-get(8)`: "resynchronize the package index files") |
| `apt-get upgrade` | installs newer versions of installed packages, and "under no circumstances are currently installed packages removed" |
| `apt-get install P` | installs `P` and its dependencies |
| `apt-get remove P` | removes the package but **keeps its configuration files** |
| `apt-get purge P` | removes it **and its configuration files** |
| `apt-get autoremove` | removes packages that were installed only as dependencies and are no longer needed |
| `apt-get -s ...` | **simulate**: show what would happen, change nothing |
| `dpkg -S /path` | which package owns this file |
| `dpkg -L P` | which files this package installed |
| `dpkg -l P`, `dpkg -s P` | status of the package |
| `apt-cache policy P` | installed version, candidate version, and which repository offers it |

### Updates and security

Updates are mostly the same mechanism: the `noble-security` suite delivers fixed versions, and `apt-get upgrade` installs them. Ubuntu can do this **automatically**: Lab 6 shows `unattended-upgrades` enabled and a config with `APT::Periodic::Unattended-Upgrade "1"`. Trade-off: automatic fixes close holes quickly; they also change a running system without anyone asking (a restart may be needed for a new kernel or library to take effect: I did not test that).

### Approaches and trade-offs

- **Distribution packages versus other ways** (snaps, containers, building from source, language package managers). Distribution packages are integrated, signed, and security-patched by one team, but they lag behind upstream. Containers (modules 8 and 9) bundle their own userland and are independent of the host's packages, at the cost of owning their updates. (General knowledge; I did not compare them.)
- **Remove versus purge.** `remove` keeps the configuration so a reinstall restores the setup; `purge` leaves no trace. The choice depends on whether the configuration should come back (Lab 7).
- **Pinning and holding** a version (`apt-mark hold`) stops a package from upgrading, which protects a working system and also blocks its security fixes. I did not test it.

---

## 6. Diagrams

### Who can do what: the questions the kernel asks

![Diagram: how the kernel checks file permissions: owner bits, group bits, ACL, other bits; UID 0 skips it.](images/d10_1.png)

(The order of these checks is the standard description; I tested the outcomes in Lab 5 but not the order.)

### apt and dpkg

![Diagram: apt install: apt verifies and downloads the packages, then dpkg unpacks them and updates the package database.](images/d10_2.png)

---

## 7. Hands-on labs

All labs ran on the throwaway VM as the user `ubuntu` (who has `sudo` without a password).

### Lab 1: Read the account files

*Safe.*

```bash
ls -l /etc/passwd /etc/shadow /etc/group | awk '{print $1,$3,$4,$9}'
grep '^ubuntu:' /etc/passwd
sudo awk -F: '$1=="ubuntu"{print $1": password-field-starts-with["substr($2,1,1)"] last-change="$3" min="$4" max="$5" warn="$6}' /etc/shadow
grep -E '^(UID_MIN|UID_MAX|SYS_UID_MIN|SYS_UID_MAX|PASS_MAX_DAYS|UMASK)' /etc/login.defs
echo "accounts with UID >= 1000 (excluding nobody): $(awk -F: '$3>=1000 && $3<65534{print $1}' /etc/passwd | tr '\n' ' ')"
echo "accounts with a nologin/false shell: $(grep -c -E '(nologin|false)$' /etc/passwd) of $(wc -l < /etc/passwd)"
grep -E '^(root|www-data|systemd-resolve|nobody):' /etc/passwd
id
```

**[RAN]**

```
-rw-r--r-- root root /etc/group
-rw-r--r-- root root /etc/passwd
-rw-r----- root shadow /etc/shadow
ubuntu:x:1000:1000:Ubuntu:/home/ubuntu:/bin/bash
ubuntu: password-field-starts-with[!] last-change=20811 min=0 max=99999 warn=7
UMASK		022
PASS_MAX_DAYS	99999
UID_MIN			 1000
UID_MAX			60000
accounts with UID >= 1000 (excluding nobody): ubuntu 
accounts with a nologin/false shell: 30 of 33
root:x:0:0:root:/root:/bin/bash
www-data:x:33:33:www-data:/var/www:/usr/sbin/nologin
nobody:x:65534:65534:nobody:/nonexistent:/usr/sbin/nologin
systemd-resolve:x:991:991:systemd Resolver:/:/usr/sbin/nologin
uid=1000(ubuntu) gid=1000(ubuntu) groups=1000(ubuntu),4(adm),24(cdrom),27(sudo),30(dip),105(lxd)
```

**How to read it.**

- **Permissions.** `passwd` and `group` are world-readable; `shadow` is `rw-r-----`, readable only by root and the `shadow` group, as expected.
- `ubuntu` has UID 1000, the first normal UID (`UID_MIN`). The `x` says "password data is in shadow". In `shadow`, the password field **starts with `!`**: this account has **no usable password**; I print only the first character, never the hash. The date `20811` is a count of **days since 1 January 1970** (my reading; the page I fetched lists the field but I did not check the unit). Minimum age 0, maximum age 99999 days (effectively never expires, as `PASS_MAX_DAYS 99999` says), warning 7 days.
- Only **one** normal user exists. Two lines in `login.defs` are missing from the output: `SYS_UID_MIN` and `SYS_UID_MAX` are not set in Ubuntu's file (my grep shows only uncommented lines), so the system-account range comes from somewhere else. `www-data` (33) and `nobody` (65534) are old fixed IDs; `systemd-resolve` has **991**, below 1000 but not among the oldest. I did not find out how it was chosen.
- **30 of 33** accounts cannot log in (`nologin` or `false` shell). `ubuntu` is also in `sudo` (27), `adm` (4, readers of log files), `lxd` (105) and a few more.

### Lab 2: Create users and groups; the `-G` trap

*Needs sudo. Creates and, at the end of Lab 5, removes the users `bob` and `carol` and the groups `devs` and `ops`.*

```bash
sudo groupadd devs; sudo groupadd ops
sudo useradd -m -s /bin/bash bob; sudo useradd -m -s /bin/bash carol
grep -E '^(bob|carol):' /etc/passwd
sudo awk -F: '$1=="bob"{print "shadow: "$1" password-field=["$2"]"}' /etc/shadow
sudo ls -ld /home/bob | awk '{print $1,$3,$4,$9}'; sudo ls -A /home/bob | tr '\n' ' '; echo
sudo usermod -aG devs,ops bob; echo "after usermod -aG devs,ops: $(id bob)"
sudo usermod -G devs bob;      echo "after usermod -G devs (no -a): $(id bob)"
sudo usermod -aG ops bob;      echo "after usermod -aG ops:        $(id bob)"
```

**[RAN]**

```
bob:x:1001:1003::/home/bob:/bin/bash
carol:x:1002:1004::/home/carol:/bin/bash
shadow: bob password-field=[!]
drwxr-x--- bob bob /home/bob
.bash_logout .bashrc .profile 
after usermod -aG devs,ops: uid=1001(bob) gid=1003(bob) groups=1003(bob),1001(devs),1002(ops)
after usermod -G devs (no -a): uid=1001(bob) gid=1003(bob) groups=1003(bob),1001(devs)
after usermod -aG ops:        uid=1001(bob) gid=1003(bob) groups=1003(bob),1001(devs),1002(ops)
```

(Without `sudo`, my first `ls` of `/home/bob` got `Permission denied`: the folder is `drwxr-x---` and owned by `bob`. The block above uses `sudo`.)

**How to read it.**

- `useradd -m` created the account, a **private group `bob` (GID 1003)** with the same name, and the home folder `/home/bob` with mode `drwxr-x---`: **others cannot enter**. Ubuntu's default is private groups and private homes. `useradd -m` filled the folder with three starter files (`.bash_logout`, `.bashrc`, `.profile`), copied from the skeleton folder.
- The new account has `!` in the shadow field: **no password**, so nobody can log in as bob with a password until one is set. I did not set a password (there is no need, and I avoid putting passwords in lab text).
- **The trap.** `usermod -aG devs,ops bob` adds two groups. Then `usermod -G devs bob` (no `-a`) **sets the list to `devs` only**: `ops` disappeared silently. Only `-aG` adds.
- The groups take effect at the **next login**; `id bob` reads the files, so it already shows the change, but a running session of bob would not see it. (General knowledge, not tested.)

### Lab 3: Lock, disable, nologin

*Needs sudo.*

```bash
sudo passwd -l bob >/dev/null; sudo awk -F: '$1=="bob"{print "after passwd -l: ["$2"]"}' /etc/shadow
sudo -u bob true && echo "sudo -u bob still works (locking only blocks password logins)"
sudo chage -l bob | grep -i -E 'account expires|password expires'
sudo usermod --expiredate 1 bob; sudo chage -l bob | grep -i 'account expires'; sudo usermod --expiredate "" bob
sudo usermod -s /usr/sbin/nologin bob; echo "--- su to a nologin account:"; sudo su - bob; echo "exit=$?"; sudo usermod -s /bin/bash bob
```

**[RAN]**

```
after passwd -l: [!]
sudo -u bob still works (locking only blocks password logins)
Password expires					: never
Account expires						: never
Number of days of warning before password expires	: 7
Account expires						: Jan 02, 1970
--- su to a nologin account:
This account is currently not available.
exit=1
```

**How to read it.**

- The password field was already `!` (no password), so `passwd -l` shows no visible change here. On an account with a real hash, it would put a `!` in front of it. I did not test that, to avoid setting a password.
- `sudo -u bob true` **still works**: root can always become bob. Locking a password does not stop that, or ssh-key logins (`passwd(1)`: it "does not disable the account").
- `chage -l` shows ageing: neither the password nor the account expires (the third line matched my `grep` only because it contains the words "password expires"). `usermod --expiredate 1` sets the expiry to day 1 after the epoch: **Jan 02, 1970**, in the past, which disables the account; I then cleared it with an empty value.
- With the shell `nologin`, `su` prints the refusal message and exits with status 1 (`nologin(8)`). I restored the shell afterwards.

### Lab 4: `sudo`, sudoers and `visudo`

*Needs sudo. Installs one file in `/etc/sudoers.d` and removes it at the end of Lab 5.*

```bash
sudo -l | tail -4
sudo ls -l /etc/sudoers.d | awk 'NR>1{print $1,$3,$4,$9}'
sudo cat /etc/sudoers.d/90-cloud-init-users | grep -v '^#' | grep -v '^$'
sudo grep -v -E '^(#|$)' /etc/sudoers | head -8
echo "--- a bad sudoers file is caught by visudo -c:"
printf 'bob ALL=(root) NOPASSWD /usr/bin/id\n' > /tmp/bad-sudoers; sudo visudo -cf /tmp/bad-sudoers; echo "visudo exit=$?"
echo "--- a good one, installed with mode 0440:"
printf 'bob ALL=(root) NOPASSWD: /usr/bin/systemctl status ssh\n' > /tmp/bob-limited
sudo visudo -cf /tmp/bob-limited && sudo install -m 0440 -o root -g root /tmp/bob-limited /etc/sudoers.d/bob-limited
sudo ls -l /etc/sudoers.d/bob-limited | awk '{print $1,$3,$4,$9}'
echo "bob may run:"; sudo -u bob sudo -n -l | tail -2
echo "bob: systemctl status ssh ->"; sudo -u bob sudo -n systemctl status ssh 2>&1 | head -1 | cut -c1-70
echo "bob: id (not allowed) ->"; sudo -u bob sudo -n id 2>&1 | head -2
```

**[RAN]**

```

User ubuntu may run the following commands on course-lab:
    (ALL : ALL) ALL
    (ALL) NOPASSWD: ALL
-r--r----- root root 90-cloud-init-users
-r--r----- root root README
ubuntu ALL=(ALL) NOPASSWD:ALL
Defaults	env_reset
Defaults	mail_badpass
Defaults	secure_path="/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin:/snap/bin"
Defaults	use_pty
root	ALL=(ALL:ALL) ALL
%admin ALL=(ALL) ALL
%sudo	ALL=(ALL:ALL) ALL
@includedir /etc/sudoers.d
--- a bad sudoers file is caught by visudo -c:
/tmp/bad-sudoers:1:36: syntax error
bob ALL=(root) NOPASSWD /usr/bin/id
                                   ^
visudo exit=1
--- a good one, installed with mode 0440:
/tmp/bob-limited: parsed OK
-r--r----- root root /etc/sudoers.d/bob-limited
bob may run:
User bob may run the following commands on course-lab:
    (root) NOPASSWD: /usr/bin/systemctl status ssh
bob: systemctl status ssh ->
● ssh.service - OpenBSD Secure Shell server
bob: id (not allowed) ->
sudo: a password is required
```

(The first line of the output is empty: `tail -4` cut `sudo -l`'s heading. Without `sudo`, `ls /etc/sudoers.d` gives `Permission denied`: the folder is readable only by root.)

**How to read it.**

- `sudo -l` for `ubuntu`: two rules both match: `(ALL : ALL) ALL` (from the `%sudo` group, which `ubuntu` is in, with a password) and `(ALL) NOPASSWD: ALL` (the cloud-init file, no password).
- The folder holds the cloud image's file `90-cloud-init-users` and a `README`, both read-only (`-r--r-----`, mode 0440, owner root). That file is the **whole reason `sudo` never asks me for a password**: `ubuntu ALL=(ALL) NOPASSWD:ALL`.
- `/etc/sudoers` itself sets `env_reset`, a fixed `secure_path`, `use_pty` (run commands in a pseudo-terminal; I did not look up why), rules for `root`, `%admin` and `%sudo`, and ends with `@includedir /etc/sudoers.d`: that is how the folder is read.
- **The bad file:** I left out the colon after `NOPASSWD`. `visudo -cf` reports `syntax error` with a caret at the position (line 1, column 36) and **exit status 1**. Installing that file would have broken `sudo` for everyone. The check costs nothing.
- **The good file** parses OK and was installed with `install -m 0440`: it shows as `-r--r-----`, root-owned, the same as the cloud image's own file. (I copied that mode; I did not look up whether `sudo` insists on it.)
- bob **may run exactly one command**. `systemctl status ssh` worked with no password. `id` was refused: `a password is required` (I used `-n`, "non-interactive", so it failed instead of asking, and bob has no password anyway).

### Lab 5: A shared folder: setgid and ACL

*Needs sudo. Uses `/srv/proj`, removed at the end.*

```bash
sudo mkdir /srv/proj; sudo chgrp devs /srv/proj; sudo chmod 775 /srv/proj
sudo -u bob touch /srv/proj/before.txt; echo "(no setgid)"; ls -l /srv/proj | awk 'NR>1{print $1,$3,$4,$9}'
sudo chmod 2775 /srv/proj; sudo -u bob touch /srv/proj/after.txt; sudo -u bob mkdir /srv/proj/sub
echo "(setgid on the folder)"; ls -l /srv/proj | awk 'NR>1{print $1,$3,$4,$9}'; ls -ld /srv/proj | awk '{print $1,$3,$4,$9}'
echo "carol (not in devs) writes to the folder:"; sudo -u carol touch /srv/proj/carol.txt 2>&1 | cut -c1-80
sudo -u bob bash -c 'echo plan > /srv/proj/plan.txt; chmod 640 /srv/proj/plan.txt'
echo "carol reads plan.txt (mode 640, group devs):"; sudo -u carol cat /srv/proj/plan.txt 2>&1 | cut -c1-80
sudo setfacl -m u:carol:r /srv/proj/plan.txt
echo "after setfacl -m u:carol:r:"; ls -l /srv/proj/plan.txt | awk '{print $1,$3,$4,$9}'; getfacl -p /srv/proj/plan.txt 2>/dev/null
echo "carol reads it now:"; sudo -u carol cat /srv/proj/plan.txt
echo "carol writes it:"; sudo -u carol bash -c 'echo x >> /srv/proj/plan.txt' 2>&1 | cut -c1-80
```

**[RAN]**

```
(no setgid)
-rw-rw-r-- bob bob before.txt
(setgid on the folder)
-rw-rw-r-- bob devs after.txt
-rw-rw-r-- bob bob before.txt
drwxrwsr-x bob devs sub
drwxrwsr-x root devs /srv/proj
carol (not in devs) writes to the folder:
touch: cannot touch '/srv/proj/carol.txt': Permission denied
carol reads plan.txt (mode 640, group devs):
cat: /srv/proj/plan.txt: Permission denied
after setfacl -m u:carol:r:
-rw-r-----+ bob devs /srv/proj/plan.txt
# file: /srv/proj/plan.txt
# owner: bob
# group: devs
user::rw-
user:carol:r--
group::r--
mask::r--
other::---

carol reads it now:
plan
carol writes it:
bash: line 1: /srv/proj/plan.txt: Permission denied
```

**How to read it.**

- **Without setgid**, `before.txt` belongs to group `bob`, bob's private group: teammates in `devs` could not write to it. With the bit (`chmod 2775`, the `s` in `drwxrwsr-x`), `after.txt` got group **`devs`**, and the new subfolder `sub` got the group **and the `s`**, so the rule keeps going down.
- **Carol**, who is not in `devs`, cannot write in the folder (the `other` bits are `r-x`) and cannot read `plan.txt` (`rw-r-----`: `other` has nothing).
- **`setfacl -m u:carol:r`** added one entry. `ls -l` now shows **`+`** after the mode. `getfacl` lists the entries: the owner, the extra entry `user:carol:r--`, the group, the **mask** `r--`, and others. Carol can **read** now, and **still cannot write**, because the entry only grants `r`.
- The `getfacl` list ends with an empty line (the tool prints it).
- **Cleanup.** My script then removed the sudoers file, the users (`userdel -r`), the groups and the folder, and printed: `left: 0 users, 0 groups; /home: ubuntu ; /srv: 0 entries; sudoers.d: 90-cloud-init-users README`.

### Lab 6: Packages: what is installed, and where from

*Safe, except `apt-get update`, which only refreshes the indexes (needs sudo).*

```bash
echo "installed packages: $(dpkg -l | grep -c '^ii')"
dpkg -S /usr/bin/ls; dpkg -S /usr/bin/ping
dpkg -L coreutils | head -3; echo "files in coreutils: $(dpkg -L coreutils | wc -l)"
dpkg -s coreutils | grep -E '^(Package|Status|Version|Priority|Section)'
grep -v '^#' /etc/apt/sources.list.d/ubuntu.sources | grep -v '^$' | head -12
ls /usr/share/keyrings | grep -i ubuntu | head -5
sudo apt-get update 2>&1 | head -4 | cut -c1-110
echo "upgradable packages: $(apt list --upgradable 2>/dev/null | grep -c upgradable)"
apt-get -s install apache2 | grep -E "^The following NEW" -A3 | head -5 | cut -c1-120
apt-get -s install apache2 | tail -1
apt-cache depends --no-recommends --no-suggests apache2 | head -8
cat /etc/apt/apt.conf.d/20auto-upgrades | grep -v '^//'; systemctl is-enabled unattended-upgrades
```

**[RAN]** (`head -5` keeps five keyring names; there are 16 files with `ubuntu` in the name)

```
installed packages: 714
coreutils: /usr/bin/ls
iputils-ping: /usr/bin/ping
/.
/usr
/usr/bin
files in coreutils: 371
Package: coreutils
Status: install ok installed
Priority: required
Section: utils
Version: 9.4-3ubuntu6.3
Types: deb
URIs: http://archive.ubuntu.com/ubuntu
Suites: noble noble-updates noble-backports
Components: main universe restricted multiverse
Signed-By: /usr/share/keyrings/ubuntu-archive-keyring.gpg
Types: deb
URIs: http://security.ubuntu.com/ubuntu
Suites: noble-security
Components: main universe restricted multiverse
Signed-By: /usr/share/keyrings/ubuntu-archive-keyring.gpg
ubuntu-archive-keyring.gpg
ubuntu-archive-removed-keys.gpg
ubuntu-cloudimage-keyring.gpg
ubuntu-cloudimage-removed-keys.gpg
ubuntu-master-keyring.gpg
Hit:1 http://archive.ubuntu.com/ubuntu noble InRelease
Hit:2 http://archive.ubuntu.com/ubuntu noble-updates InRelease
Hit:3 http://security.ubuntu.com/ubuntu noble-security InRelease
Hit:4 http://archive.ubuntu.com/ubuntu noble-backports InRelease
upgradable packages: 50
The following NEW packages will be installed:
  apache2 apache2-bin apache2-data apache2-utils libapr1t64
  libaprutil1-dbd-sqlite3 libaprutil1-ldap libaprutil1t64 liblua5.4-0 ssl-cert
0 upgraded, 10 newly installed, 0 to remove and 50 not upgraded.
apache2
  PreDepends: init-system-helpers
  Depends: apache2-bin
  Depends: apache2-data
  Depends: apache2-utils
  Depends: media-types
  Depends: <perl:any>
    perl
APT::Periodic::Update-Package-Lists "1";
APT::Periodic::Unattended-Upgrade "1";
enabled
```

**How to read it.**

- **714 packages** are installed. `dpkg -S` tells which package **owns** a file: `ls` comes from `coreutils`, `ping` from `iputils-ping`. `dpkg -L coreutils` lists the 371 files (the first entries are directories). `dpkg -s` gives the status `install ok installed` and the version.
- **Where from:** two `deb822` stanzas: the main archive (suites `noble`, `noble-updates`, `noble-backports`) and a separate **security** server (`noble-security`). Both use **`Signed-By: /usr/share/keyrings/ubuntu-archive-keyring.gpg`**. That file is the root of trust (section 5). The keyrings folder holds many more, such as the cloud image's own and several for paid "Ubuntu Pro" repositories.
- `apt-get update` fetched four `InRelease` files (**`InRelease`** is a `Release` file with its signature included in one file, as I understand it; the `apt-secure` page names `Release` files). `Hit` means "the index has not changed since last time".
- **50 packages can be upgraded.** This VM had not been updated since it was built (I did not run `upgrade`).
- **Simulation.** `apt-get -s install apache2` shows the dependency resolution **without changing anything**: ten new packages (the web server, its helpers, shared libraries, a certificate helper). `apt-cache depends` lists direct dependencies (`Depends`) of `apache2` itself. `apache2` was **not** installed afterwards (`dpkg -l apache2` found no package).
- **Automatic updates:** `unattended-upgrades` is enabled, and the periodic settings are `1` (daily, as I understand `Periodic` values: I did not look it up).

### Lab 7: `remove` versus `purge`

*Needs sudo. **Changes the system**: removes and purges the package `screen`, then installs it again at the end.*

`screen` (a terminal multiplexer) comes with this cloud image and has a configuration file, `/etc/screenrc`, which makes it a good example. **A note about my first run:** I meant to install it for the test, but it was already installed, so my first attempt removed a package that came with the image. I reinstalled it, **re-ran the block below from the start**, and reinstalled it again at the end, so the VM is back in its original state.

```bash
apt-cache policy screen | head -4
dpkg -l screen | tail -1 | awk '{print $1,$2,$3}'; dpkg -S /usr/bin/screen; dpkg -L screen | grep -E '^/etc'
sudo apt-get remove -y -qq screen >/dev/null 2>&1; echo "after remove:"; dpkg -l screen | tail -1 | awk '{print $1,$2}'; ls /etc/screenrc; ls /usr/bin/screen 2>&1 | cut -c1-60
sudo apt-get purge -y -qq screen >/dev/null 2>&1; echo "after purge:"; dpkg -l screen 2>&1 | tail -1 | cut -c1-70; ls /etc/screenrc 2>&1
sudo apt-get install -y -qq screen >/dev/null 2>&1; dpkg -l screen | tail -1 | awk '{print $1,$2}'   # put it back
```

**[RAN]**

```
screen:
  Installed: 4.9.1-1ubuntu1
  Candidate: 4.9.1-1ubuntu1
  Version table:
ii screen 4.9.1-1ubuntu1
screen: /usr/bin/screen
/etc
/etc/init.d
/etc/init.d/screen-cleanup
/etc/screenrc
/etc/tmpfiles.d
after remove:
rc screen
/etc/screenrc
ls: cannot access '/usr/bin/screen': No such file or directo
after purge:
un  screen         <none>       <none>       (no description available
ls: cannot access '/etc/screenrc': No such file or directory
ii screen
```

**How to read it.**

- **Before:** the status `ii` (wanted: install, state: installed). `dpkg -L` lists, among others, `/etc/screenrc` and an init script as part of the package. `/etc` and `/etc/init.d` are folders.
- **After `remove`:** the program is gone (`/usr/bin/screen` does not exist), **but `/etc/screenrc` is still there**, and the status is **`rc`**: removed, configuration remains. (My reading of the two letters: `r` for "removed" and `c` for "config files remain".)
- **After `purge`:** `/etc/screenrc` is gone and `dpkg -l` says **`un`**: unknown, not installed.
- This is what allows a service to be removed, reinstalled later and found with its settings intact. `purge` is for a clean slate.

### Lab 8: Why minibox extracts its rootfs as root

*Needs sudo. Uses `/tmp/t10`, removed at the end.*

```bash
mkdir /tmp/t10 && cd /tmp/t10 && mkdir src && touch src/f && sudo chown root:root src/f && sudo tar -cf t.tar src
mkdir asuser asroot; tar -xf t.tar -C asuser 2>&1 | head -2; sudo tar -xf t.tar -C asroot
echo "extracted as ubuntu:"; ls -ln asuser/src | awk 'NR>1{print $3,$4,$9}'
echo "extracted as root:  "; ls -ln asroot/src | awk 'NR>1{print $3,$4,$9}'
cd /tmp; sudo rm -rf /tmp/t10
```

**[RAN]**

```
extracted as ubuntu:
1000 1000 f
extracted as root:  
0 0 f
```

**How to read it.** The archive holds a file owned by root (UID 0). Extracted by a **normal user**, the file becomes owned by **that user** (1000): a normal user cannot create files owned by someone else, so `tar` does not try. Extracted by **root**, the file keeps its owner, **0**. A root filesystem for a container is full of files that must belong to root (module 5: `setuid` programs, `/etc/shadow`). Extracted as a normal user they would belong to the normal user, and the container's `root` could not be told apart from a normal user. That is why `tests/fetch-rootfs.sh` runs `tar` through `sudo`, and says so in its comment.

---

## 8. Where this shows up in minibox

Commit `46feebd`. This module touches minibox's test scripts, not its C code.

| Concept | Where | What it shows |
|---|---|---|
| Extract as root | [`tests/fetch-rootfs.sh` line 20](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/tests/fetch-rootfs.sh#L20): `$SUDO tar -xzf "$TMP/$FILE" -C "$DEST"`, with the comment "as root, so the files keep their root owner" | Lab 8. |
| Use `sudo` only if not root | lines [7-8](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/tests/fetch-rootfs.sh#L7): `SUDO=sudo`, then `[ "$(id -u)" -eq 0 ] && SUDO=` | A common script idiom: ask `id -u` (the effective UID, section 2), and do not call `sudo` if the script already runs as root (in a CI container, `sudo` may not even exist). The same pattern is in `tests/run.sh` ([lines 12-13](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/tests/run.sh#L12)). |
| Why the tests need root | `mb() { $SUDO "$MB" run "$@" 2>&1; }`, [`tests/run.sh` line 34](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/tests/run.sh#L34) | minibox calls `clone` with namespace flags, which needs `CAP_SYS_ADMIN` (module 8), so every container run goes through `sudo`. |
| Temp files and clean-up | `TMP=$(mktemp -d)` and `trap 'rm -rf "$TMP"' EXIT` ([lines 15-16](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/tests/fetch-rootfs.sh#L15)) | The download goes to a private temporary folder, removed when the script exits, whatever the outcome. |
| Packages in CI | `.github/workflows/ci.yml`: `sudo apt-get update && sudo apt-get install -y libseccomp-dev` (lines 18 and 31), on `ubuntu-24.04` | The build needs the seccomp library's headers, a package installed with `apt` (module 9, Lab 5 used the same one). `update` first, so apt knows the current index (section 5). |
| The root filesystem | the Alpine mini root filesystem downloaded by the script | It is itself a set of packages, unpacked, from another distribution. Its own package manager (`apk`) is a different tool; I did not use it. |

---

## 9. Review questions

**1. Why does `/etc/passwd` have an `x` where the password was, and who can read `/etc/shadow`?**

*Answer:* `/etc/passwd` must be readable by everyone (programs map UIDs to names), so storing the password hashes there would let anyone try to crack them. They moved to `/etc/shadow`, readable only by root and the `shadow` group; `passwd` keeps an `x` as a pointer.

**2. `bob` is in groups `devs` and `ops`. Someone runs `usermod -G devs bob`. What are his groups now, and what should have been typed?**

*Answer:* Only `devs` (plus his primary group): `-G` sets the list and **removes** the others. To add one group, use `usermod -aG devs bob`.

**3. Why is it safer to put a new sudoers rule in a separate file, check it with `visudo -cf`, and install it with mode 0440?**

*Answer:* A syntax error in sudoers can stop `sudo` from working at all, locking out the administrator, and the check finds the error before the file is live (Lab 4: the missing colon was caught with exit status 1). Separate files in `/etc/sudoers.d` also make a rule easy to add and remove without touching the main file. The mode follows the convention for these files.

**4. A shared folder has mode 775 and group `devs`, but files that bob creates there are not writable by his teammates. What is the cause, and what is the fix?**

*Answer:* New files get bob's **primary group** (`bob`), not `devs`. Set the **set-group-ID bit** on the folder (`chmod 2775`): new files and subfolders inherit the folder's group (Lab 5).

**5. What is the difference between `apt-get remove` and `apt-get purge`, and which tool says which package owns `/usr/bin/ls`?**

*Answer:* `remove` deletes the program but keeps its configuration files (status `rc`); `purge` deletes the configuration too (Lab 7). `dpkg -S /usr/bin/ls` says `coreutils` (Lab 6).

---

## 10. Practical exercise

**Goal:** set up a service account and a team folder, and give one person one privileged command.

**Do this** (in the VM):

1. Create a **system** account `appsvc` with no login shell and no home folder, and a normal user `dev`. Create a group `appteam` and add `dev` to it. Check `id appsvc` and try to `su` to `appsvc`.
2. Create `/srv/app`, owned by `appsvc` with group `appteam`, mode that lets members of the group write and that makes new files inherit the group.
3. As `dev`, create a file in it. As `appsvc`, create another. As `nobody`, try to create one.
4. Write a sudoers rule that lets `dev`, and only `dev`, run exactly `systemctl is-active ssh` as root without a password. Validate it with `visudo -cf` before installing it. Test the allowed command and one other command.
5. **Predict first:** what UID range will `appsvc` get, and what will `su` print?
6. Clean up everything.

<details>
<summary>Solution (try first)</summary>

```bash
sudo useradd -r -s /usr/sbin/nologin -M appsvc
sudo useradd -m -s /bin/bash dev
sudo groupadd appteam; sudo usermod -aG appteam dev
id appsvc; sudo su - appsvc
sudo mkdir /srv/app; sudo chown appsvc:appteam /srv/app; sudo chmod 2775 /srv/app
sudo -u dev touch /srv/app/dev-note.txt; sudo -u appsvc touch /srv/app/svc.log; sudo -u nobody touch /srv/app/x
printf 'dev ALL=(root) NOPASSWD: /usr/bin/systemctl is-active ssh\n' > /tmp/dev-rule
sudo visudo -cf /tmp/dev-rule && sudo install -m 0440 -o root -g root /tmp/dev-rule /etc/sudoers.d/dev-rule
sudo -u dev sudo -n systemctl is-active ssh; sudo -u dev sudo -n systemctl stop ssh
# clean up
sudo rm -f /etc/sudoers.d/dev-rule /tmp/dev-rule; sudo userdel -r dev; sudo userdel appsvc; sudo groupdel appteam; sudo rm -rf /srv/app
```

**[RAN]** on the VM. Results: `id appsvc` printed `uid=999(appsvc) gid=988(appsvc) groups=988(appsvc)` (`-r` gave a UID **below 1000**: a system account), and `ls /home/appsvc` failed (no home folder). `su` printed `su: warning: cannot change directory to /home/appsvc: No such file or directory` and then `This account is currently not available.`, exit 1. The folder was `drwxrwsr-x appsvc appteam`. `dev`'s file got group `appteam` (`-rw-rw-r-- dev appteam dev-note.txt`), `appsvc` could write, and `nobody` got `Permission denied`. `visudo` reported `parsed OK`. `dev`'s allowed command printed `active`; `systemctl stop ssh` printed `sudo: a password is required`. After the cleanup, no `dev`, `appsvc` or `appteam` entries remained, `/srv` was empty, and `ssh` was still `active`.

Step 5: the system range is below 1000: here 999 (my prediction, from section 2, held). I did not see where the number comes from.

</details>

---

## 11. Sources and what I checked

**Checked by running** on the throwaway VM: every output marked **[RAN]**. Everything I created (users, groups, folders, the sudoers files, temporary files) was removed, and I checked afterwards that the account files, `/home`, `/srv` and `/etc/sudoers.d` were back to their original state. The one package I removed (`screen`, Lab 7) was reinstalled, and `dpkg -l` shows `ii` again.

**Checked on man7.org and other pages** (fetched, paraphrased):

- [passwd(5)](https://man7.org/linux/man-pages/man5/passwd.5.html), [shadow(5)](https://man7.org/linux/man-pages/man5/shadow.5.html), [group(5)](https://man7.org/linux/man-pages/man5/group.5.html), [login.defs(5)](https://man7.org/linux/man-pages/man5/login.defs.5.html): the fields; `!` locks; defaults `UID_MIN` 1000, `UID_MAX` 60000. (The `credentials(7)` page says nothing about system versus normal users; the fact comes from `login.defs(5)`.)
- [useradd(8)](https://man7.org/linux/man-pages/man8/useradd.8.html), [usermod(8)](https://man7.org/linux/man-pages/man8/usermod.8.html), [userdel(8)](https://man7.org/linux/man-pages/man8/userdel.8.html), [passwd(1)](https://man7.org/linux/man-pages/man1/passwd.1.html), [chage(1)](https://man7.org/linux/man-pages/man1/chage.1.html), [nologin(8)](https://man7.org/linux/man-pages/man8/nologin.8.html).
- [sudoers(5)](https://www.sudo.ws/docs/man/sudoers.man/) (read about 80,000 of its characters verbatim): the rule format, `NOPASSWD`, `@includedir`, `env_reset`, `secure_path`. It gave no general explanation of why `visudo` exists in the part I read.
- [acl(5)](https://man7.org/linux/man-pages/man5/acl.5.html), [setfacl(1)](https://man7.org/linux/man-pages/man1/setfacl.1.html) (`getfacl(1)` was not fetched), [inode(7)](https://man7.org/linux/man-pages/man7/inode.7.html) (set-group-ID on directories).
- [apt-get(8)](https://manpages.ubuntu.com/manpages/noble/man8/apt-get.8.html), [dpkg(1)](https://manpages.ubuntu.com/manpages/noble/man1/dpkg.1.html), [apt-secure(8)](https://manpages.ubuntu.com/manpages/noble/man8/apt-secure.8.html), [sources.list(5)](https://manpages.ubuntu.com/manpages/noble/man5/sources.list.5.html).

**Not verified, so treat as background:**

- That the shadow date `20811` is days since the epoch, and the `Periodic` settings' meaning.
- The checksum chain from `Release` to package, which is my summary of `apt-secure(8)`; I did not tamper with a repository to see it refuse. `InRelease` as "signed Release in one file".
- What `use_pty` does; the required mode of sudoers files; what `Components` mean beyond "e.g. main restricted".
- How the UID 991 or 999 of system accounts is chosen on Ubuntu.
- The ACL **mask** and **default ACLs** (read, not tested); that ACLs are lost by some copy tools; group changes taking effect at the next login.
- That a `sudo` rule allowing an editor or pager is as dangerous as root; directory services; snaps and other packaging systems; `apt-mark hold`; whether a restart is needed after automatic updates.
- Setting or locking a **real** password (I never set one).
- Lab 6's list of 16 keyring files is not shown in full here.

*Next: [Module 11: Administration II: systemd, logs and storage](11-admin-systemd-logs-storage.md).*
