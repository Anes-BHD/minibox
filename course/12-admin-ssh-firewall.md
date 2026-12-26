# Module 12: Administration III: SSH and the firewall

*About 120 minutes with the labs. Needs: the Ubuntu 24.04 VM (a throwaway one). Builds on modules [7](07-networking.md) (networking, netfilter), [9](09-capabilities-seccomp-security.md) (security), [10](10-admin-users-permissions-packages.md) (users) and [11](11-admin-systemd-logs-storage.md) (systemd).*

**Learning goals:**

- explain how SSH proves who the server is and who the user is, in plain words
- create a key pair, authorize it, and log in with it
- read `sshd` configuration, harden it, and test it without locking the administrator out
- diagnose the five most common "Permission denied (publickey)" causes from the server log
- use SSH for a tunnel and for a single forced command
- explain a firewall as a list of rules at netfilter hooks, with a default policy
- write an `nftables` ruleset, check it before loading, and explain why rule order and `ct state` matter
- use `ufw` safely, with a rollback timer

**Labs and labels.** **[RAN]** means I ran it on Ubuntu 24.04.5, kernel 6.8.0-155-generic, x86-64, in the throwaway VM (OpenSSH 9.6p1, `nft` and `ufw` 0.36.2). Ports, PIDs and key fingerprints are different on every run: other runs will not match.

**Safety labels.** Lab 1 and 5 only read (**Safe**). Labs 2 to 4 start a **second** `sshd`, on port 2222 and only on `127.0.0.1`, and create two temporary users. **They never touch the real `sshd` on port 22.** Labs 6 and 7 build a **network namespace** (module 8) and load firewall rules **inside it**; the only change that touches the VM's own firewall is Lab 7, which switches `ufw` on for a minute **with a timer that switches it off again**. **A firewall rule that blocks SSH can lock the administrator out of a remote machine for good, and an edit to `sshd_config` that breaks `sshd` can do the same.** Practise in a VM, and a second session should stay open.

---

## 1. The problem

Take a machine rented in a data centre. Nobody can sit in front of it. Two questions:

1. **How does a user get a shell on it safely?** The network between the user and the machine is not trusted: anyone along the way can read or alter what is sent. The user has to be sure of talking to the right machine, and the machine has to be sure of who is connecting.
2. **How is it decided who may talk to which of its ports?** A machine runs many services. Most should be reachable by few people, or by nobody outside.

SSH answers the first; a **firewall** answers the second.

---

## 2. SSH

### What it is

**SSH** (Secure Shell) is a protocol for running commands and moving data on a remote machine over an encrypted connection. `ssh(1)` describes the client as the tool for logging into a remote machine and running commands there, with encrypted communication between hosts that do not trust each other. The server side is **`sshd`**, the daemon that listens on **port 22** (module 7), does the key exchange, authenticates the user and starts the session. On this VM, systemd listens on port 22 for it (module 11, Lab 1).

### Trust has two directions

**1. The client must know it reached the right server.** Every server has **host keys**, long-lived key pairs stored in `/etc/ssh/` (Lab 1: `ssh_host_ed25519_key` is mode `rw-------`, owned by root, with a public half `.pub`). On first contact, the client shows the **fingerprint** (a short hash) of the server's public key, and the user is expected to compare it with a trusted source. After the user accepts, the client saves the key in `~/.ssh/known_hosts` (`ssh(1)`: "a fingerprint of the server's public key is presented to the user"). **Next time, the key must match.** If it does not, ssh warns and refuses (Lab 3, step 6). That is the defence against someone pretending to be the server (a **man-in-the-middle**, someone who sits between client and server and relays the traffic). The weak point is the first connection: accepting a fingerprint without checking may mean trusting the wrong machine. This model is called **trust on first use**.

**2. The server must know who is connecting.** Two main ways:

- **Password:** the user types a secret and the server compares it. Anyone who guesses or steals it is that user. Bots on the internet try common passwords against every `sshd`, all day.
- **Public key:** the user holds a **private key** that never leaves the client machine, and the server holds only the matching **public key**. To log in, the client **signs** data with the private key; the server checks the signature with the public key. `RFC 4252` section 7 puts it this way: "the possession of a private key serves as authentication". The server learns that the client holds the private key without ever receiving it. What is signed, according to the RFC, includes the **session identifier** (from the key exchange) and the request fields, so a signature cannot be replayed in another session. (My summary of RFC 4252 section 7 as the helper read it; I did not test replay.)

Public-key authentication is both safer (a long random key, no secret travels) and more convenient (no typing).

### Key pairs and files

`ssh-keygen -t ed25519 -f NAME` makes a key pair: `NAME` (private) and `NAME.pub` (public). **ed25519** is a modern key type; `ssh-keygen(1)` lists it among the choices (and says the default type is ecdsa; I picked ed25519 explicitly, as in the labs). `-N ''` means "no passphrase"; with a passphrase the private key file is encrypted and the passphrase has to be typed to use it, or load it into an **agent** once (below). `ssh-keygen -lf FILE` prints a **fingerprint**.

| File | What | Rules |
|---|---|---|
| `~/.ssh/id_ed25519` (client) | the user's private key | must not be readable by others: "ssh will simply ignore a private key file if it is accessible by others" (`ssh(1)`). Lab 3 shows the warning |
| `~/.ssh/id_ed25519.pub` | the public half | safe to share |
| `~/.ssh/known_hosts` (client) | the host keys already accepted | ssh hashes the host names on Ubuntu (Lab 2 shows `\|1\|...`) |
| `~/.ssh/authorized_keys` (**server**, in the *target user's* home) | the public keys allowed to log in as that user | one key per line |
| `/etc/ssh/sshd_config` (+ `sshd_config.d/*.conf`) | server settings | Lab 1 |
| `/etc/ssh/ssh_host_*_key` (+ `.pub`) | the server's identity | private ones `rw-------` root |

**A line in `authorized_keys`** has the fields: optional **options**, the key type, the base64 key, a comment. Options go first, comma-separated (`sshd(8)`, AUTHORIZED_KEYS FILE FORMAT). Two useful ones: **`command="..."`** forces that command whenever the key is used (the client's requested command is ignored), and **`restrict`** turns off port, agent and X11 forwarding, terminals and `~/.ssh/rc`. A key with `restrict,command="backup.sh"` can do exactly one thing: ideal for automation. Lab 4 uses it.

**Permissions on the server side matter too.** By default (`StrictModes yes`, Lab 1) `sshd` refuses keys if the home folder or `.ssh` can be written by others, since someone else could then replace `authorized_keys`. Lab 3 shows the exact log line.

### The server configuration

`sshd_config` has one setting per line, `Keyword value`. **The first obtained value wins** for each keyword (`sshd_config(5)`), and Ubuntu's file starts with `Include /etc/ssh/sshd_config.d/*.conf` (line 12 in Lab 1), so a drop-in file is read **before** the rest and wins. Lab 1 proves the rule on a file with two contradicting lines. `Match` blocks apply their settings to matching users or addresses, until the next `Match`.

The settings that matter most for security:

| Setting | Meaning | On this VM (from `sshd -T`) |
|---|---|---|
| `PasswordAuthentication` | allow password login | `no`, set by the cloud image's drop-in (default `yes`) |
| `PubkeyAuthentication` | allow key login | `yes` |
| `KbdInteractiveAuthentication` | another challenge-response method (used by PAM for passwords and codes) | `no` (the man page default is `yes`) |
| `PermitRootLogin` | may root log in directly. Values: `yes`, `prohibit-password`, `forced-commands-only`, `no` | `without-password`: this appears to be an old name for `prohibit-password`, "key but no password" (my reading; not verified) |
| `AllowUsers` | only these users may log in | not set: everyone |
| `MaxAuthTries` | how many tries per connection | 6 (the default) |
| `Port` | where to listen | 22 |
| `X11Forwarding` | forward graphical programs | **`yes`**, although the man page default is `no`: **a distribution may change defaults.** Always ask the running server with `sshd -T` |
| `AuthorizedKeysFile` | where keys are looked up | `.ssh/authorized_keys .ssh/authorized_keys2` |

**`sshd -t`** checks the configuration for errors; **`sshd -T`** also prints the **effective** configuration, defaults included (`sshd(8)`). Use `-t` before every reload.

### Tunnels, agents and automation

- **Port forwarding.** `ssh -L 8080:127.0.0.1:8000 user@host` makes the **local** port 8080 lead, through the encrypted connection, to port 8000 **as seen from the server** (`ssh(1)`: "forwards connections to a local TCP port ... to a host and port on the remote side"). It reaches a service that listens only on the server's `127.0.0.1`. Lab 4 does it.
- **The agent.** `ssh-agent` is "a program to hold private keys used for public key authentication" (`ssh-agent(1)`). A passphrase-protected key is unlocked once with `ssh-add`; later logins use the agent without asking. Lab 4 shows it, with a throwaway passphrase.
- **Forced commands** (above) are the right tool for scripts and deploys.

### Hardening: a checklist

1. **Keys only:** `PasswordAuthentication no` (and `KbdInteractiveAuthentication no`).
2. **No direct root login:** `PermitRootLogin no`; log in as a normal user and use `sudo` (module 10).
3. **Limit who may log in:** `AllowUsers` or a group.
4. **Few tries:** `MaxAuthTries` low.
5. **Turn off what is not used:** forwarding of X11 and agent, with `X11Forwarding no`.
6. **Keep it patched:** module 10.
7. **Test before relying on it:** `sshd -t`, then a **second session** that stays open while a new one is tested.

### Approaches and trade-offs

- **Keys versus passwords.** Keys remove guessing, and cost key management: a lost laptop holds the key (use a passphrase), and a departed colleague's key must be removed from every `authorized_keys`. For many machines, teams use **certificates** or central systems; I did not test those.
- **A different port.** Moving `sshd` off port 22 reduces log noise from bots; it does not stop a scanner (general knowledge, not tested). Do not count it as security.
- **Rate limiting and ban tools** (such as `fail2ban`) add protection against guessing; with keys only they matter less. I did not test any.
- **Agent forwarding** (`ssh -A`) lets a remote machine use the local agent; whoever controls that machine can use the keys while the user is connected (general knowledge; I did not test). Prefer `ProxyJump` through a **bastion host** (a single hardened entry machine), which I also did not test.
- **Trust on first use** is convenient and open to a first-contact attack. Compare fingerprints from a second channel (the cloud console, for example) when it matters.

---

## 3. The firewall

### Where it lives

Module 7 introduced **netfilter**: places inside the kernel's network code where packets can be inspected and judged. They are called **hooks**: `prerouting`, `input`, `forward`, `output`, `postrouting` (`nft(8)` lists these, plus `ingress` for some families). A packet for this machine passes `prerouting` and then `input`; a packet being routed through passes `forward`; a packet from a local program passes `output`. **`nftables`** is the current rule system on top of netfilter, controlled with the **`nft`** command.

### Vocabulary

- A **table** holds chains; its **family** (`ip`, `ip6`, `inet` for both) says which packets.
- A **chain** is an ordered list of rules. A **base chain** is attached to a hook, with a **type** (`filter`), a **hook** and a **priority** (a number; lower runs first; names exist: `raw` -300, `mangle` -150, `dstnat` -100, `filter` 0, `security` 50, `srcnat` 100). `filter` at priority 0 is where firewalls usually live.
- A **rule** is a list of **matches** (source address, `tcp dport 22`, `ct state established`) and a **statement**, such as `accept`, `drop`, `reject`, `counter` or `log`.
- A **policy** is what happens to a packet that no rule decided: `accept` (the default) or `drop` (`nft(8)`: "Supported policy values are accept (which is the default) or drop").
- **`accept`, `drop` and `reject` end the evaluation of the chain** (a verdict). `drop` throws the packet away silently; `reject` answers with an error (module 7: refused versus timeout). **`counter` and `log` do not end it**: evaluation moves on to the next rule (Lab 6 proves it for `counter`).
- **`ct state`** matches the **connection-tracking** state (module 7): `new`, `established`, `related`, `invalid`. **A firewall that only allows `new` connections to port 22 must also allow `established,related` packets**, or the replies are dropped (Lab 6 shows that failing).

### Two ways to build a firewall

- **Default allow** (policy `accept`, rules that block specific things). Easy to start; everything forgotten stays open.
- **Default deny** (policy `drop`, rules that allow specific things). Safer; everything forgotten stays closed, and what is needed has to be remembered (SSH first, or the administrator is locked out).

Servers normally use default deny for incoming traffic. Outgoing is usually left open, which is the choice `ufw` also makes by default (Lab 7: `deny (incoming), allow (outgoing)`).

### A minimal good ruleset

```
table inet filter {
  chain input {
    type filter hook input priority 0; policy drop;
    iifname "lo" accept                          # local traffic on the loopback
    ct state invalid drop                        # packets that belong to no valid connection
    ct state established,related accept          # replies to what we started, and related traffic
    ip saddr 10.77.0.0/24 tcp dport 22 accept    # SSH only from our network
    tcp dport 80 accept                          # a public web server
    icmp type echo-request limit rate 5/second accept   # ping, but not a flood
  }
}
```

Order matters: **rules run top to bottom and the first verdict wins.** The common pattern is: loopback, established, then specific allows.

### Front ends and files

- **`nft -f FILE`** loads a ruleset from a file; **`nft -c -f FILE`** only **checks** it, without loading (what Lab 6 shows, catching a typo; I did not find the option in the page text I read); **`nft list ruleset`** prints the current rules, in a form that can be fed back to `nft -f` (the page calls it the equivalent of iptables-save and iptables-restore).
- **`ufw`** ("Uncomplicated Firewall") is a front end for people who do not want to write rules: `ufw allow 22/tcp`, `ufw default deny incoming`, `ufw enable`. `ufw(8)`: `enable` reloads the firewall and enables it on boot; `reset` disables it and returns it to the installation defaults. **On Ubuntu `ufw` is off by default**: "ufw by default is initially disabled" (Ubuntu server documentation), and Lab 5 shows `Status: inactive`. On this VM `ufw` drives `iptables`, which is the `nf_tables` flavour (`iptables v1.8.10 (nf_tables)`), so its rules end up in `nft list ruleset` in tables marked "managed by iptables-nft, do not touch" (Lab 7).
- **Cloud firewalls** (security groups, network ACLs) sit **outside** the machine, at the provider's network. They are a different layer from the host firewall; a good setup uses both. (General knowledge; I did not use a cloud.)

### Approaches and trade-offs

- **Default deny** is safe and unforgiving; **default allow** is forgiving and leaky.
- **`drop` versus `reject`.** `drop` hides the port from scanners and makes honest clients wait for a timeout (3 seconds in module 7); `reject` gives a fast, clear error. Many admins drop packets from the internet and reject from the internal network.
- **Host firewall versus network firewall.** A host firewall protects each machine from its neighbours; a network firewall protects a whole zone. Do not rely on the second to excuse the first.
- **`nft` directly versus `ufw`.** `ufw` is quick for the common cases and hard to extend; `nft` can express anything, and the whole ruleset has to be held in the head.
- **The lock-out risk.** Every change to a remote machine's firewall can cut the administrator's own session. Habits that prevent it: allow SSH **before** enabling, keep a second session, test rules with `-c`, and use a **rollback timer** (Lab 7).

---

## 4. Diagrams

### SSH login with a public key

![Diagram: an SSH login with a public key between client and server.](images/d12_1.png)

### A packet meets the firewall (the namespace of Lab 6)

![Diagram: a packet meets the input chain: rules are checked in order, and the policy decides when none matches.](images/d12_2.png)

---

## 5. Hands-on labs

All labs ran on the throwaway VM as the user `ubuntu` (who has `sudo` without a password). Labs 2 to 4 follow each other (Lab 2 creates what Labs 3 and 4 use, and Lab 4 cleans it up). Labs 6 and 7 follow each other (Lab 7 cleans up).

### Lab 1: The real `sshd`: configuration and what it listens on

*Safe.*

```bash
ssh -V 2>&1
ls /etc/ssh | tr '\n' ' '; echo
sudo ssh-keygen -lf /etc/ssh/ssh_host_ed25519_key.pub
ls -l /etc/ssh/ssh_host_ed25519_key /etc/ssh/ssh_host_ed25519_key.pub | awk '{print $1,$3,$4,$9}'
grep -n -E '^(Include|PasswordAuthentication|KbdInteractiveAuthentication|UsePAM|X11Forwarding|PermitRootLogin)' /etc/ssh/sshd_config
grep -v -E '^\s*(#|$)' /etc/ssh/sshd_config.d/60-cloudimg-settings.conf
sudo sshd -T | grep -E '^(port|permitrootlogin|pubkeyauthentication|passwordauthentication|kbdinteractiveauthentication|maxauthtries|x11forwarding|strictmodes|authorizedkeysfile) '
sudo sshd -t && echo "config test: OK"
echo "--- first value wins"
mkdir -p /tmp/s12; printf 'PasswordAuthentication yes\nPasswordAuthentication no\n' > /tmp/s12/t.conf
sudo sshd -T -f /tmp/s12/t.conf 2>&1 | grep -E '^passwordauthentication '
rm -rf /tmp/s12
echo "--- who listens"
sudo ss -ltnp | grep ':22 ' | cut -c1-110
```

**[RAN]**

```
OpenSSH_9.6p1 Ubuntu-3ubuntu13.20, OpenSSL 3.0.13 30 Jan 2024
moduli ssh_config ssh_config.d ssh_host_ecdsa_key ssh_host_ecdsa_key.pub ssh_host_ed25519_key ssh_host_ed25519_key.pub ssh_host_rsa_key ssh_host_rsa_key.pub ssh_import_id sshd_config sshd_config.d 
256 SHA256:jyVX91x0UdIjrh0yhILQ4QorDHr9j95zm+y0H07N4H8 root@course-lab (ED25519)
-rw------- root root /etc/ssh/ssh_host_ed25519_key
-rw-r--r-- root root /etc/ssh/ssh_host_ed25519_key.pub
12:Include /etc/ssh/sshd_config.d/*.conf
71:KbdInteractiveAuthentication no
94:UsePAM yes
99:X11Forwarding yes
PasswordAuthentication no
port 22
maxauthtries 6
permitrootlogin without-password
pubkeyauthentication yes
passwordauthentication no
kbdinteractiveauthentication no
x11forwarding yes
strictmodes yes
authorizedkeysfile .ssh/authorized_keys .ssh/authorized_keys2
config test: OK
--- first value wins
passwordauthentication yes
--- who listens
LISTEN 0      4096         0.0.0.0:22        0.0.0.0:*    users:(("sshd",pid=983,fd=3),("systemd",pid=1,fd=77)
LISTEN 0      4096            [::]:22           [::]:*    users:(("sshd",pid=983,fd=4),("systemd",pid=1,fd=78)
```

**How to read it.**

- The server is **OpenSSH 9.6**. `/etc/ssh` holds the three host key pairs (rsa, ecdsa, ed25519), `sshd_config` and the drop-in folder.
- **The host key's fingerprint** is `SHA256:jyVX91...` (the label `root@course-lab` is only a comment). **This is the string a client should compare on first contact.** The private half is `rw-------` and root-owned, the public half is world-readable.
- `Include` is on **line 12**, near the top. The cloud image's drop-in contains one line, `PasswordAuthentication no`. Because the drop-in is read first, it **wins** over anything lower in the file. `sshd_config` itself has no `PasswordAuthentication` line in the lines my `grep` found, only `KbdInteractiveAuthentication no`, `UsePAM yes` and `X11Forwarding yes`.
- **`sshd -T` shows the truth**: password login is off, keys are on, root may log in only without a password (`without-password`), six tries, and **X11 forwarding is on** even though the man page default is `no`: Ubuntu's file changes that. Reading the man page alone would have been misleading.
- **First value wins, shown:** a file with `yes` then `no` gives **`yes`**.
- `sshd` appears on port 22 **and** `systemd` (PID 1) holds the same sockets (`fd=77`, `fd=78`): that is the **socket activation** from module 11: systemd opened the port and passed it on.

### Lab 2: Keys, a second `sshd`, and a first login

*Needs sudo. **Changes the system**: creates the users `alice` and `bob`, files in `/tmp/k` and `/tmp/sshd2`, and starts a second `sshd` on `127.0.0.1:2222`. Lab 4 removes it all.*

```bash
sudo useradd -m -s /bin/bash alice; sudo useradd -m -s /bin/bash bob
mkdir -p /tmp/k /tmp/sshd2
ssh-keygen -q -t ed25519 -N '' -C alice-demo -f /tmp/k/alice
ssh-keygen -q -t ed25519 -N '' -C bob-demo -f /tmp/k/bob
ls -l /tmp/k | awk 'NR>1{print $1,$9}'
ssh-keygen -lf /tmp/k/alice.pub
echo "--- a second sshd on port 2222, so the real one is never touched"
sudo ssh-keygen -q -t ed25519 -N '' -f /tmp/sshd2/host_ed25519
cat > /tmp/sshd2/sshd_config <<'XEOF'
Port 2222
ListenAddress 127.0.0.1
HostKey /tmp/sshd2/host_ed25519
PidFile /tmp/sshd2/sshd.pid
PasswordAuthentication no
KbdInteractiveAuthentication no
PermitRootLogin no
AllowUsers alice
MaxAuthTries 2
PubkeyAuthentication yes
UsePAM yes
AuthorizedKeysFile .ssh/authorized_keys
LogLevel VERBOSE
XEOF
sudo sshd -t -f /tmp/sshd2/sshd_config && echo "config test: OK"
sudo /usr/sbin/sshd -f /tmp/sshd2/sshd_config -E /tmp/sshd2/log
sleep 1; sudo ss -ltnp | grep ':2222 ' | cut -c1-100
SSH() { ssh -o BatchMode=yes -o UserKnownHostsFile=/tmp/k/known_hosts -o StrictHostKeyChecking=accept-new -o IdentitiesOnly=yes -p 2222 "$@"; }
echo "--- before the key is authorized"
SSH -i /tmp/k/alice alice@127.0.0.1 id 2>&1 | tail -1
sudo install -d -m 700 -o alice -g alice /home/alice/.ssh
sudo install -m 600 -o alice -g alice /tmp/k/alice.pub /home/alice/.ssh/authorized_keys
echo "--- after"
SSH -i /tmp/k/alice alice@127.0.0.1 'id; echo "SSH_CONNECTION=$SSH_CONNECTION"' 2>&1
echo "--- what the client and server say, step by step"
SSH -v -i /tmp/k/alice alice@127.0.0.1 true 2>&1 | grep -E "Offering public key|Server accepts key|Authenticated to|Authentications that can continue" | cut -c1-110
echo "--- the host key the client remembered, and the server's real one"
ssh-keygen -lf /tmp/k/known_hosts | cut -c1-100
ssh-keygen -lf /tmp/sshd2/host_ed25519.pub | cut -c1-100
echo "--- server log"
sudo grep -E "Accepted publickey|Failed publickey|userauth_pubkey" /tmp/sshd2/log | cut -c1-120
```

**[RAN]**

```
-rw------- alice
-rw-r--r-- alice.pub
-rw------- bob
-rw-r--r-- bob.pub
256 SHA256:Tjmrt7CYI20zVlNrmM3lf4jarthkim+S7I+2DP5aNG0 alice-demo (ED25519)
--- a second sshd on port 2222, so the real one is never touched
config test: OK
LISTEN 0      128        127.0.0.1:2222      0.0.0.0:*    users:(("sshd",pid=24845,fd=4))           
--- before the key is authorized
alice@127.0.0.1: Permission denied (publickey).
--- after
uid=1001(alice) gid=1001(alice) groups=1001(alice)
SSH_CONNECTION=127.0.0.1 33080 127.0.0.1 2222
--- what the client and server say, step by step
debug1: Authentications that can continue: publickey
debug1: Offering public key: /tmp/k/alice ED25519 SHA256:Tjmrt7CYI20zVlNrmM3lf4jarthkim+S7I+2DP5aNG0 explicit
debug1: Server accepts key: /tmp/k/alice ED25519 SHA256:Tjmrt7CYI20zVlNrmM3lf4jarthkim+S7I+2DP5aNG0 explicit
Authenticated to 127.0.0.1 ([127.0.0.1]:2222) using "publickey".
--- the host key the client remembered, and the server's real one
256 SHA256:uLMtkKH1Rta7KhSKWDQFUCptjNtamExEF06kicIHbkQ |1|fW3AmRca7fybwf300W8FFhoP5lk=|oFbrErH81nSL/
256 SHA256:uLMtkKH1Rta7KhSKWDQFUCptjNtamExEF06kicIHbkQ root@course-lab (ED25519)
--- server log
Failed publickey for alice from 127.0.0.1 port 33070 ssh2: ED25519 SHA256:Tjmrt7CYI20zVlNrmM3lf4jarthkim+S7I+2DP5aNG0
Accepted publickey for alice from 127.0.0.1 port 33080 ssh2: ED25519 SHA256:Tjmrt7CYI20zVlNrmM3lf4jarthkim+S7I+2DP5aNG0
Accepted publickey for alice from 127.0.0.1 port 33086 ssh2: ED25519 SHA256:Tjmrt7CYI20zVlNrmM3lf4jarthkim+S7I+2DP5aNG0
```

**How to read it.**

- `ssh-keygen` made **two files per key**: the private one `rw-------`, the public `rw-r--r--`. The fingerprint line is the key's identity in the logs.
- The second `sshd` listens on **`127.0.0.1:2222` only**, so it is reachable only from this machine. The `SSH` function adds `BatchMode=yes` (never ask a question, fail instead), a private `known_hosts` file, `StrictHostKeyChecking=accept-new` (accept an **unknown** host key without asking, **but still refuse a changed one**) and `IdentitiesOnly=yes` (use only the key I name).
- **Before** the key is in `authorized_keys`: `Permission denied (publickey)`. The server's log says `Failed publickey`. **After** we install the public key with mode 600 in a 700 folder owned by alice: login works and `id` runs **as alice**. `SSH_CONNECTION` shows client address and port, server address and port.
- **The handshake in words** (the `-v` lines): the server says it accepts only `publickey`; the client **offers** the key (by fingerprint); the server **accepts** it (it found it in `authorized_keys`); then the signature step happens and ssh prints `Authenticated ... using "publickey"`. The signature itself does not appear in this output. These are the middle steps of the diagram in section 4.
- **The host key was remembered:** the fingerprint in `known_hosts` equals the server's real host key fingerprint (`SHA256:uLMtkK...` both). The host name in `known_hosts` is **hashed** (`|1|...`).
- **Server log:** one `Failed publickey` (the first try) and then `Accepted publickey` twice (the login and the `-v` run). The log lines have no timestamps in this file: `sshd -E` wrote them without.
- My account `alice` has **no password**: the shadow field is `!` (module 10), and key login works with `UsePAM yes`. I believe `sshd` refuses accounts with a locked password when PAM is off, but I did not test `UsePAM no`.

### Lab 3: Five ways "Permission denied (publickey)" happens

*Needs sudo. Continues Lab 2.*

```bash
SSH() { ssh -o BatchMode=yes -o UserKnownHostsFile=/tmp/k/known_hosts -o StrictHostKeyChecking=accept-new -o IdentitiesOnly=yes -p 2222 "$@"; }
echo "--- 1. the server does not offer passwords"
SSH -o PreferredAuthentications=password -o PubkeyAuthentication=no alice@127.0.0.1 id 2>&1 | tail -1
echo "--- 2. a private key that others can read"
cp /tmp/k/alice /tmp/k/alice-open; chmod 644 /tmp/k/alice-open
SSH -i /tmp/k/alice-open alice@127.0.0.1 id 2>&1 | grep -E "UNPROTECTED|Permissions|Permission denied" | cut -c1-100
echo "--- 3. the server refuses a home folder that others can write"
sudo chmod 777 /home/alice
SSH -i /tmp/k/alice alice@127.0.0.1 id 2>&1 | tail -1
sudo grep -E "bad ownership" /tmp/sshd2/log | tail -1 | cut -c1-120
sudo chmod 750 /home/alice
SSH -i /tmp/k/alice alice@127.0.0.1 id 2>&1 | tail -1
echo "--- 4. a valid key for a user who is not in AllowUsers"
sudo install -d -m 700 -o bob -g bob /home/bob/.ssh; sudo install -m 600 -o bob -g bob /tmp/k/bob.pub /home/bob/.ssh/authorized_keys
SSH -i /tmp/k/bob bob@127.0.0.1 id 2>&1 | tail -1
sudo grep -E "not allowed" /tmp/sshd2/log | tail -1 | cut -c1-120
echo "--- 5. MaxAuthTries 2, three wrong keys"
for n in 1 2 3; do ssh-keygen -q -t ed25519 -N '' -f /tmp/k/wrong$n; done
SSH -i /tmp/k/wrong1 -i /tmp/k/wrong2 -i /tmp/k/wrong3 alice@127.0.0.1 id 2>&1 | tail -2
sudo grep -E "maximum authentication" /tmp/sshd2/log | tail -1 | cut -c1-110
echo "--- 6. the server's host key changes"
sudo kill $(sudo cat /tmp/sshd2/sshd.pid); sleep 1
sudo rm /tmp/sshd2/host_ed25519 /tmp/sshd2/host_ed25519.pub; sudo ssh-keygen -q -t ed25519 -N '' -f /tmp/sshd2/host_ed25519
sudo /usr/sbin/sshd -f /tmp/sshd2/sshd_config -E /tmp/sshd2/log; sleep 1
SSH -i /tmp/k/alice alice@127.0.0.1 id 2>&1 | grep -E "WARNING|Host key verification failed|identification" | cut -c1-100
ssh-keygen -q -R '[127.0.0.1]:2222' -f /tmp/k/known_hosts 2>&1 | head -1 | cut -c1-80
SSH -i /tmp/k/alice alice@127.0.0.1 id 2>&1 | tail -1
```

**[RAN]**

```
--- 1. the server does not offer passwords
alice@127.0.0.1: Permission denied (publickey).
--- 2. a private key that others can read
@         WARNING: UNPROTECTED PRIVATE KEY FILE!          @
Permissions 0644 for '/tmp/k/alice-open' are too open.
alice@127.0.0.1: Permission denied (publickey).
--- 3. the server refuses a home folder that others can write
alice@127.0.0.1: Permission denied (publickey).
Authentication refused: bad ownership or modes for directory /home/alice
uid=1001(alice) gid=1001(alice) groups=1001(alice)
--- 4. a valid key for a user who is not in AllowUsers
bob@127.0.0.1: Permission denied (publickey).
User bob from 127.0.0.1 not allowed because not listed in AllowUsers
--- 5. MaxAuthTries 2, three wrong keys
Received disconnect from 127.0.0.1 port 2222:2: Too many authentication failures
Disconnected from 127.0.0.1 port 2222
maximum authentication attempts exceeded for alice from 127.0.0.1 port 33130 ssh2 [preauth]
--- 6. the server's host key changes
@    WARNING: REMOTE HOST IDENTIFICATION HAS CHANGED!     @
Host key verification failed.
/tmp/k/known_hosts updated.
uid=1001(alice) gid=1001(alice) groups=1001(alice)
```

**How to read it.**

1. **No passwords offered.** The server's only method is `publickey`; a client asking for a password gets the same `Permission denied (publickey)` text. The list in parentheses names the methods that are **still available**, and it is the first thing to read in an SSH error.
2. **A private key readable by others.** The **client** warns `UNPROTECTED PRIVATE KEY FILE` and says that mode `0644` is too open; it then ignores the key, so the login fails. The fix is `chmod 600`. This failure is local: the server never sees a key.
3. **A home folder that others can write.** The client sees only `Permission denied`; **the explanation is in the server's log**: `Authentication refused: bad ownership or modes for directory /home/alice`. After `chmod 750`, the same key works. When the client says nothing useful, **read the server's log** (`journalctl -u ssh` on a normal system; here my file from `-E`).
4. **A user who is not in `AllowUsers`.** The key is valid and the answer is still `Permission denied`; the log says `User bob ... not allowed because not listed in AllowUsers`.
5. **Too many tries.** With `MaxAuthTries 2`, a client that offers three wrong keys is **disconnected after the second**: `Too many authentication failures`. I believe this bites people who have many keys in an agent, because ssh offers them one after another (general knowledge; not tested). `IdentitiesOnly=yes` with `-i`, as in these labs, avoids it.
6. **A changed host key.** I stopped the server, made a new host key and restarted it. The client prints a large **`REMOTE HOST IDENTIFICATION HAS CHANGED!`** warning and `Host key verification failed`, **even though `StrictHostKeyChecking=accept-new` was on**: `accept-new` accepts *new* hosts only. A reinstalled server really does look like this; so does an attack, so check before accepting. `ssh-keygen -R` removes the old entry, and the next login records the new key (the line `known_hosts updated` appears) and succeeds.

### Lab 4: A tunnel, a forced command, the agent, and clean-up

*Needs sudo. Continues Lab 3, then removes everything from Labs 2 to 4.*

```bash
SSH() { ssh -o BatchMode=yes -o UserKnownHostsFile=/tmp/k/known_hosts -o StrictHostKeyChecking=accept-new -o IdentitiesOnly=yes -p 2222 "$@"; }
echo "--- 1. a tunnel: reach a service that listens only on 127.0.0.1:8000"
mkdir -p /tmp/www && echo "secret page" > /tmp/www/index.html
python3 -m http.server 8000 --bind 127.0.0.1 --directory /tmp/www >/dev/null 2>&1 &
echo $! > /tmp/www/pid
sleep 1
SSH -i /tmp/k/alice -N -f -L 8080:127.0.0.1:8000 alice@127.0.0.1
sleep 1
ss -ltnp 2>/dev/null | grep -E ':(8000|8080) ' | awk '{print $4, $6}' | cut -c1-70
curl -s http://127.0.0.1:8080/ | head -c 40
TP=$(ss -ltnp 2>/dev/null | grep ':8080 ' | grep -o 'pid=[0-9]*' | head -1 | cut -d= -f2); kill $TP; kill $(cat /tmp/www/pid)
echo "--- 2. a key that can run one command only"
ssh-keygen -q -t ed25519 -N '' -C forced -f /tmp/k/forced
printf 'restrict,command="echo only-this-runs" %s\n' "$(cat /tmp/k/forced.pub)" | sudo tee -a /home/alice/.ssh/authorized_keys >/dev/null
SSH -i /tmp/k/forced alice@127.0.0.1 'cat /etc/passwd' 2>&1 | tail -1
echo "--- 3. a key with a passphrase, and the agent"
ssh-keygen -q -t ed25519 -N 'demo-passphrase' -C withpass -f /tmp/k/withpass
sudo tee -a /home/alice/.ssh/authorized_keys < /tmp/k/withpass.pub >/dev/null
echo "without the agent:"; SSH -i /tmp/k/withpass alice@127.0.0.1 id 2>&1 | tail -1
printf '#!/bin/sh\necho demo-passphrase\n' > /tmp/k/askpass.sh; chmod 700 /tmp/k/askpass.sh
eval "$(ssh-agent -s)" >/dev/null
SSH_ASKPASS=/tmp/k/askpass.sh SSH_ASKPASS_REQUIRE=force ssh-add /tmp/k/withpass 2>&1 | tail -1 | cut -c1-80
ssh-add -l | cut -c1-100
echo "with the agent (no -i):"; ssh -o BatchMode=yes -o UserKnownHostsFile=/tmp/k/known_hosts -p 2222 alice@127.0.0.1 id 2>&1 | tail -1
ssh-agent -k | tail -1
echo "--- cleanup"
sudo kill $(sudo cat /tmp/sshd2/sshd.pid); sleep 1
sudo userdel -r alice 2>&1 | grep -v "mail spool"; sudo userdel -r bob 2>&1 | grep -v "mail spool"
sudo rm -rf /tmp/k /tmp/sshd2 /tmp/www /tmp/m12lab*.sh
echo "left: sshd on 2222: $(sudo ss -ltn | grep -c ':2222 '), users alice/bob: $(grep -c -E '^(alice|bob):' /etc/passwd), real sshd: $(systemctl is-active ssh)"
```

**[RAN]**

```
--- 1. a tunnel: reach a service that listens only on 127.0.0.1:8000
127.0.0.1:8080 users:(("ssh",pid=25258,fd=5))
127.0.0.1:8000 users:(("python3",pid=25253,fd=3))
[::1]:8080 users:(("ssh",pid=25258,fd=4))
secret page
--- 2. a key that can run one command only
only-this-runs
--- 3. a key with a passphrase, and the agent
without the agent:
alice@127.0.0.1: Permission denied (publickey).
Identity added: /tmp/k/withpass (withpass)
256 SHA256:ez58w4TC36/PVyCVWj+oh3EtbJh8xWSEXRZ3cWE+Ras withpass (ED25519)
with the agent (no -i):
uid=1001(alice) gid=1001(alice) groups=1001(alice)
echo Agent pid 25391 killed;
--- cleanup
left: sshd on 2222: 0, users alice/bob: 0, real sshd: active
```

(In my first run of this lab, the Python server was started inside a subshell, so my `kill` hit the wrong process and the server stayed alive: a later run then found port 8000 busy. I stopped that server (a process I had started) and changed the lab to start it directly. The block above is the fixed one. The `-N -f` options mean "no command, go to the background" (`-N`) once connected (`-f`); the `ss` line shows the tunnel's end in the `ssh` process.)

**How to read it.**

1. **The tunnel.** `python3 -m http.server` listens on **`127.0.0.1:8000`**: reachable only from this machine. `ssh -L 8080:127.0.0.1:8000` made the **`ssh` process** listen on **`127.0.0.1:8080`** (and `[::1]:8080` on IPv6). `curl` to port 8080 returned the page: the request went into the encrypted connection and came out at port 8000 *as seen by the server*. This is how to reach a database or a dashboard that is not exposed to the network. (Here client and server are the same machine, so the trick is invisible; with a real remote server, port 8000 would be on the remote machine.)
2. **A forced command.** The key in `authorized_keys` has `restrict,command="echo only-this-runs"`. Asking to run `cat /etc/passwd` printed **`only-this-runs`**: the server ran **its** command and ignored mine. This is the tool for deploy keys and backups.
3. **Passphrase and agent.** A key with a passphrase cannot be used in `BatchMode` (there is nobody to type it): `Permission denied (publickey)`. After `ssh-add` unlocked it (my `SSH_ASKPASS` script answered the prompt non-interactively with the **throwaway passphrase**; never put a real passphrase in a script) the agent holds it, `ssh-add -l` lists its fingerprint, and **a login without `-i` works**: ssh asked the agent to sign. `ssh-agent -k` stops the agent (`echo Agent pid ... killed;` is a line meant to be `eval`ed by a shell).
4. **Cleanup:** the second `sshd` is stopped, the users and files are removed, and **the real `sshd` is still `active`.**

### Lab 5: What filters packets on this VM today

*Safe.*

```bash
sudo ufw status
iptables -V
echo "nft ruleset lines: $(sudo nft list ruleset | wc -l)"
echo "forwarding: $(sysctl -n net.ipv4.ip_forward)"
lsmod | awk '$1 ~ /^(nf_tables|nf_conntrack|nft_ct|nft_counter|ip_tables|x_tables)$/ {print $1, $2}'
```

**[RAN]**

```
Status: inactive
iptables v1.8.10 (nf_tables)
nft ruleset lines: 0
forwarding: 0
nft_ct 24576
nf_conntrack 196608
nf_tables 368640
ip_tables 32768
x_tables 65536
```

**How to read it.**

- **`ufw` is `inactive` and the nftables ruleset is empty: this VM filters nothing.** Every port that has a listener is reachable (module 7, Lab 2). A fresh Ubuntu server is protected by whatever sits in front of it, not by itself; that is why a cloud machine needs a cloud firewall or its own.
- `iptables` here is the **`nf_tables` version**: the old command name now talks to the new kernel framework (`iptables-nft`). Rules created with it are visible with `nft list ruleset` (Lab 7).
- Forwarding is **off** (`0`): this machine does not route for others (module 7, Lab 7).
- The kernel modules behind it are loaded: `nf_tables`, `nf_conntrack`, `nft_ct` (the `ct state` match) and the old `ip_tables` and `x_tables`; the second column is each module's size in bytes. **`nft_ct` was missing from the first run of this same command**, before I had loaded any rule that uses `ct state`: modules load on demand, as in module 6 (my reading of that difference).

### Lab 6: `nftables` in a network namespace

*Needs sudo. **Changes the system, but only inside a namespace**: creates the namespace `fw`, a virtual cable `veth-h`/`veth-c`, three listeners. Lab 7 removes them. The VM's own firewall is not touched.*

```bash
mkdir -p /tmp/s12fw && cd /tmp/s12fw
sudo ip netns add fw
sudo ip link add veth-h type veth peer name veth-c
sudo ip link set veth-c netns fw
sudo ip addr add 10.77.0.1/24 dev veth-h; sudo ip link set veth-h up
sudo ip netns exec fw ip addr add 10.77.0.2/24 dev veth-c
sudo ip netns exec fw ip link set veth-c up; sudo ip netns exec fw ip link set lo up
for p in 22 80 3306; do sudo ip netns exec fw nc -lk $p >/dev/null 2>&1 & done
sleep 1
probe() { for p in 22 80 3306; do echo "port $p: $(nc -zv -w 2 10.77.0.2 $p 2>&1 | tail -1 | cut -c1-78)"; done; ping -c1 -W1 10.77.0.2 >/dev/null 2>&1 && echo "ping: reply" || echo "ping: no reply"; }
echo "--- no rules yet"; probe
cat > rules.nft <<'XEOF'
flush ruleset
table inet filter {
  chain input {
    type filter hook input priority 0; policy drop;
    iifname "lo" accept
    ct state invalid drop
    ct state established,related accept
    ip saddr 10.77.0.0/24 tcp dport 22 counter accept
    tcp dport 80 counter accept
    icmp type echo-request limit rate 5/second counter accept
    counter comment "reached the end"
  }
}
XEOF
sudo ip netns exec fw nft -c -f rules.nft && echo "syntax check: OK"
sudo ip netns exec fw nft -f rules.nft
echo "--- policy drop, three allowed things"; probe
sudo ip netns exec fw nft list ruleset | grep -E "counter|policy" | sed 's/^\s*//'
echo "--- order matters: insert a drop for port 80 above the accept"
sudo ip netns exec fw nft insert rule inet filter input tcp dport 80 counter drop
probe | sed -n 2p
sudo ip netns exec fw nft -f rules.nft
echo "--- a counter does not decide; a later reject rule is reached"
sudo ip netns exec fw nft add rule inet filter input tcp dport 3306 reject
probe | sed -n 3p
echo "--- a typo is caught before it is loaded"
sed 's/dport 80/dprt 80/' rules.nft > bad.nft
sudo ip netns exec fw nft -c -f bad.nft 2>&1 | head -3
sudo ip netns exec fw nft -f rules.nft
echo "--- the reply path: the namespace connects OUT to a listener on the host"
nc -lk 9999 >/dev/null 2>&1 & HP=$!
sleep 1
echo "with the established rule:    $(sudo ip netns exec fw nc -zv -w 2 10.77.0.1 9999 2>&1 | tail -1 | cut -c1-78)"
grep -v "established,related" rules.nft > noest.nft
sudo ip netns exec fw nft -f noest.nft
echo "without the established rule: $(sudo ip netns exec fw nc -zv -w 2 10.77.0.1 9999 2>&1 | tail -1 | cut -c1-78)"
sudo ip netns exec fw nft -f rules.nft
kill $HP
```

**[RAN]**

```
--- no rules yet
port 22: Connection to 10.77.0.2 22 port [tcp/ssh] succeeded!
port 80: Connection to 10.77.0.2 80 port [tcp/http] succeeded!
port 3306: Connection to 10.77.0.2 3306 port [tcp/mysql] succeeded!
ping: reply
syntax check: OK
--- policy drop, three allowed things
port 22: Connection to 10.77.0.2 22 port [tcp/ssh] succeeded!
port 80: Connection to 10.77.0.2 80 port [tcp/http] succeeded!
port 3306: nc: connect to 10.77.0.2 port 3306 (tcp) timed out: Operation now in progress
ping: reply
type filter hook input priority filter; policy drop;
ip saddr 10.77.0.0/24 tcp dport 22 counter packets 1 bytes 60 accept
tcp dport 80 counter packets 1 bytes 60 accept
icmp type echo-request limit rate 5/second burst 5 packets counter packets 1 bytes 84 accept
counter packets 2 bytes 120 comment "reached the end"
--- order matters: insert a drop for port 80 above the accept
port 80: nc: connect to 10.77.0.2 port 80 (tcp) timed out: Operation now in progress
--- a counter does not decide; a later reject rule is reached
port 3306: nc: connect to 10.77.0.2 port 3306 (tcp) failed: Connection refused
--- a typo is caught before it is loaded
bad.nft:9:9-12: Error: syntax error, unexpected string
    tcp dprt 80 counter accept
        ^^^^
--- the reply path: the namespace connects OUT to a listener on the host
with the established rule:    Connection to 10.77.0.1 9999 port [tcp/*] succeeded!
without the established rule: nc: connect to 10.77.0.1 port 9999 (tcp) timed out: Operation now in progress
```

**How to read it.**

- **No rules:** everything works: three ports open and ping replies.
- **After loading the ruleset (policy drop):** ports 22 and 80 and ping work, **3306 times out**: the packet is dropped, nobody answers, the client waits for its timeout (here 2 s from `-w 2`). That is the `drop` behaviour of module 7. `nft list ruleset` shows the **counters**: one packet for each allowed rule, and **two for the last rule** (`reached the end`): the 3306 SYN and, I believe, one retransmission after about a second. (A **SYN** is the first packet of a TCP connection; counting only the first packets is also why the accepted rules show 1: the rest of an accepted connection matches `ct state established` earlier.) I did not capture the packets to confirm the retransmission. (Later, in [module 13, Lab 4](13-troubleshooting.md), the retransmits of a dropped SYN came faster than I expected, so my "about a second" is a guess I could not confirm.)
- **Order:** `nft insert rule` puts a `drop` **at the top** of the chain, above `accept`: port 80 now times out although the accept rule is still there. First verdict wins. Re-loading the file with `flush ruleset` restored it. Loading a file that starts with `flush ruleset` **replaces** the old rules in one go; the man page text I read did not say whether the replacement is atomic, so I do not claim it.
- **A counter does not decide:** the last rule is a `counter` with no verdict; a **reject rule appended after it** is still reached, and port 3306 now **fails at once** with `Connection refused` instead of timing out: reject, as in module 7.
- **Check before loading:** `nft -c -f` reports a syntax error with the **line and column** (`bad.nft:9:9-12`, the typo `dprt`) and loads nothing. It is the habit that prevents a typo from locking the administrator out.
- **The reply path:** the namespace connects **out** to the host's port 9999 (the output chain is untouched, so it is allowed). With `ct state established,related accept`, the host's reply gets in and the connection **succeeds**. Remove that one rule and the **reply is dropped by the default policy**: the connection **times out**, although we allowed nothing wrong. A default-deny firewall without the `established` rule breaks everything that starts from the inside, such as DNS and `apt`.

### Lab 7: `ufw` on the VM, with a rollback timer

*Needs sudo. **Changes the system for about a minute**: enables `ufw` on the VM itself, then resets it. **If this is adapted for a remote machine, the timer line is the safety net: do not skip it.** Removes the namespace and the files of Labs 6 and 7 at the end.*

```bash
cd /tmp/s12fw
echo "--- a safety net first: ufw is switched off again by a timer after 150 s, whatever happens"
sudo systemd-run --quiet --unit=ufw-undo --on-active=150 /usr/sbin/ufw --force disable
nc -lk 8080 >/dev/null 2>&1 & N1=$!
nc -lk 9090 >/dev/null 2>&1 & N2=$!
sleep 1
fromns() { for p in 22 8080 9090; do echo "port $p: $(sudo ip netns exec fw nc -zv -w 2 10.77.0.1 $p 2>&1 | tail -1 | cut -c1-78)"; done; }
sudo ip netns exec fw nft flush ruleset
echo "--- before ufw"; fromns
sudo ufw allow 22/tcp >/dev/null; sudo ufw allow 8080/tcp >/dev/null
sudo ufw --force enable
sudo ufw status verbose
echo "--- after ufw enable"; fromns
echo "my own session still works: $(echo yes)"
echo "iptables backend: $(iptables -V)"
echo "chains made by ufw (first 6):"; sudo nft list ruleset | grep -E '^\s+chain ufw' | head -6 | sed 's/^\s*//'
sudo ufw --force reset >/dev/null
echo "--- after ufw reset"; sudo ufw status; fromns
sudo systemctl stop ufw-undo.timer 2>/dev/null; sudo systemctl reset-failed ufw-undo.service 2>/dev/null
kill $N1 $N2
echo "--- after reset the (empty) ufw chains are still there:"; sudo nft list ruleset | grep -c "chain ufw" | xargs echo "ufw chains left:"
echo "--- cleanup"
sudo nft flush ruleset
sudo ip netns pids fw | xargs -r sudo kill
sudo ip netns del fw; cd /; rm -rf /tmp/s12fw /tmp/m12lab*.sh
echo "left: namespaces=$(ip netns list | wc -l) veth=$(ip link | grep -c veth-) ufw=$(sudo ufw status | head -1) nft lines=$(sudo nft list ruleset | wc -l) timers=$(systemctl list-timers --no-legend | grep -c ufw-undo)"
```

**[RAN]**

```
--- a safety net first: ufw is switched off again by a timer after 150 s, whatever happens
--- before ufw
port 22: Connection to 10.77.0.1 22 port [tcp/ssh] succeeded!
port 8080: Connection to 10.77.0.1 8080 port [tcp/http-alt] succeeded!
port 9090: Connection to 10.77.0.1 9090 port [tcp/*] succeeded!
Firewall is active and enabled on system startup
Status: active
Logging: on (low)
Default: deny (incoming), allow (outgoing), disabled (routed)
New profiles: skip

To                         Action      From
--                         ------      ----
22/tcp                     ALLOW IN    Anywhere                  
8080/tcp                   ALLOW IN    Anywhere                  
22/tcp (v6)                ALLOW IN    Anywhere (v6)             
8080/tcp (v6)              ALLOW IN    Anywhere (v6)             

--- after ufw enable
port 22: Connection to 10.77.0.1 22 port [tcp/ssh] succeeded!
port 8080: Connection to 10.77.0.1 8080 port [tcp/http-alt] succeeded!
port 9090: nc: connect to 10.77.0.1 port 9090 (tcp) timed out: Operation now in progress
my own session still works: yes
iptables backend: iptables v1.8.10 (nf_tables)
chains made by ufw (first 6):
# Warning: table ip filter is managed by iptables-nft, do not touch!
# Warning: table ip6 filter is managed by iptables-nft, do not touch!
chain ufw-before-logging-input {
chain ufw-before-logging-output {
chain ufw-before-logging-forward {
chain ufw-before-input {
chain ufw-before-output {
chain ufw-before-forward {
--- after ufw reset
Status: inactive
port 22: Connection to 10.77.0.1 22 port [tcp/ssh] succeeded!
port 8080: Connection to 10.77.0.1 8080 port [tcp/http-alt] succeeded!
port 9090: Connection to 10.77.0.1 9090 port [tcp/*] succeeded!
--- after reset the (empty) ufw chains are still there:
ufw chains left: 36
--- cleanup
left: namespaces=0 veth=0 ufw=Status: inactive nft lines=0 timers=0
```

**How to read it.**

- **The safety net.** `systemd-run --on-active=150` creates a **timer** (module 11) that runs `ufw --force disable` in 150 seconds, **even if I am locked out and cannot type anything**. If everything works, I stop it. This is the standard way to try a firewall change on a remote machine. (I did not test the timer firing: I stopped it first.)
- **Before ufw:** the three listeners on the host (22 is the real `sshd`, 8080 and 9090 are `nc`) all accept connections from the namespace, which plays "another machine" on the network.
- **Enabling:** I allowed 22 and 8080 **before** enabling. The status shows `Default: deny (incoming), allow (outgoing), disabled (routed)`, the two rules, **each also for IPv6** (`(v6)`), and `enabled on system startup`.
- **After:** port 22 and 8080 still connect, **9090 times out**: allowed by no rule, dropped by the default. My session survived because SSH was allowed and my established connection is covered.
- **How ufw does it here:** `iptables` is the `nf_tables` flavour, and `nft list ruleset` shows **`ufw-...` chains** in the tables `ip filter` and `ip6 filter`, with the warning that those tables are managed by `iptables-nft`. So `ufw` writes `iptables`-style rules which end up in nftables. **Do not hand-edit these tables;** go through `ufw`.
- **After `ufw reset`:** `inactive`, and all ports open again. **The 36 `ufw-` chains are still in the kernel**, empty, with policy `accept` (I checked their policy lines in an earlier run, not in this one). I flushed them with `nft flush ruleset`, which is safe **only on a machine whose ruleset was empty before**, as this VM's was in Lab 5. On a machine with other rules, do not run it.

---

## 6. Practical exercise

**Goal:** put a locked-down `sshd` and a firewall together, on one "server" (a namespace).

**Do this** (in the VM):

1. Create a user `deploy` with a key whose `authorized_keys` line forces the command `uptime -p` and uses `restrict`.
2. Write an `sshd_config` for a server that listens on `10.77.0.2:2222` in a network namespace: keys only, no root, `AllowUsers deploy`, `MaxAuthTries 3`. Run it in the namespace.
3. Write an `nftables` ruleset for the namespace: default drop for incoming; allow loopback and established; allow **only the address `10.77.0.1`** to reach port 2222; a final counter.
4. **Predict first:** (a) what happens when `deploy` connects from `10.77.0.1` and asks for `cat /etc/shadow`? (b) when it connects from `10.77.0.9`, another address on the same host? (c) when the user `ubuntu` connects from `10.77.0.1`? What will the counters say?
5. Clean up everything and verify the real `sshd` is still active.

<details>
<summary>Solution (try first)</summary>

```bash
sudo useradd -m -s /bin/bash deploy
mkdir -p /tmp/ex12 && cd /tmp/ex12
ssh-keygen -q -t ed25519 -N '' -C deploy -f deploy
sudo ssh-keygen -q -t ed25519 -N '' -f host
sudo install -d -m 700 -o deploy -g deploy /home/deploy/.ssh
printf 'restrict,command="uptime -p" %s\n' "$(cat deploy.pub)" | sudo install -m 600 -o deploy -g deploy /dev/stdin /home/deploy/.ssh/authorized_keys
cat > sshd_config <<'XEOF'
Port 2222
ListenAddress 10.77.0.2
HostKey /tmp/ex12/host
PidFile /tmp/ex12/sshd.pid
PasswordAuthentication no
KbdInteractiveAuthentication no
PermitRootLogin no
AllowUsers deploy
MaxAuthTries 3
UsePAM yes
LogLevel VERBOSE
XEOF
sudo sshd -t -f sshd_config && echo "sshd config: OK"
# a network namespace "server" with its own address
sudo ip netns add fw
sudo ip link add veth-h type veth peer name veth-c
sudo ip link set veth-c netns fw
sudo ip addr add 10.77.0.1/24 dev veth-h; sudo ip addr add 10.77.0.9/24 dev veth-h; sudo ip link set veth-h up
sudo ip netns exec fw ip addr add 10.77.0.2/24 dev veth-c
sudo ip netns exec fw ip link set veth-c up; sudo ip netns exec fw ip link set lo up
sudo ip netns exec fw /usr/sbin/sshd -f /tmp/ex12/sshd_config -E /tmp/ex12/log
cat > rules.nft <<'XEOF'
flush ruleset
table inet filter {
  chain input {
    type filter hook input priority 0; policy drop;
    iifname "lo" accept
    ct state established,related accept
    ip saddr 10.77.0.1 tcp dport 2222 counter accept
    counter comment "everything else"
  }
}
XEOF
sudo ip netns exec fw nft -c -f rules.nft && sudo ip netns exec fw nft -f rules.nft && echo "firewall loaded"
S() { ssh -o BatchMode=yes -o UserKnownHostsFile=/tmp/ex12/kh -o StrictHostKeyChecking=accept-new -o IdentitiesOnly=yes -i /tmp/ex12/deploy -p 2222 "$@"; }
echo "--- from the allowed address (10.77.0.1): the forced command runs, whatever we ask"
S deploy@10.77.0.2 'cat /etc/shadow' 2>&1 | tail -1
echo "--- from another address on the same host (10.77.0.9)"
S -b 10.77.0.9 -o ConnectTimeout=3 deploy@10.77.0.2 id 2>&1 | tail -1
echo "--- from the allowed address, but as a user who is not in AllowUsers"
S ubuntu@10.77.0.2 id 2>&1 | tail -1
sudo ip netns exec fw nft list ruleset | grep -E "counter" | sed 's/^\s*//'
sudo grep -E "Accepted|not allowed" /tmp/ex12/log | cut -c1-110
# clean up
sudo kill $(sudo cat /tmp/ex12/sshd.pid); sudo ip netns del fw
sudo userdel -r deploy 2>&1 | grep -v "mail spool"; cd /; sudo rm -rf /tmp/ex12
```

**[RAN]** on the VM. Output:

```
sshd config: OK
firewall loaded
--- from the allowed address (10.77.0.1): the forced command runs, whatever we ask
up 1 hour, 27 minutes
--- from another address on the same host (10.77.0.9)
ssh: connect to host 10.77.0.2 port 2222: Connection timed out
--- from the allowed address, but as a user who is not in AllowUsers
ubuntu@10.77.0.2: Permission denied (publickey).
ip saddr 10.77.0.1 tcp dport 2222 counter packets 2 bytes 120 accept
counter packets 3 bytes 180 comment "everything else"
Accepted key ED25519 SHA256:zE6r+mbhFH7KpAE0xJxlmqmgKxlWHUBPlgQPlYd9baY found at /home/deploy/.ssh/authorized_
Accepted key ED25519 SHA256:zE6r+mbhFH7KpAE0xJxlmqmgKxlWHUBPlgQPlYd9baY found at /home/deploy/.ssh/authorized_
Accepted publickey for deploy from 10.77.0.1 port 51454 ssh2: ED25519 SHA256:zE6r+mbhFH7KpAE0xJxlmqmgKxlWHUBPl
User ubuntu from 10.77.0.1 not allowed because not listed in AllowUsers
```

(My `cut -c1-110` truncates the lines. The first two lines look identical because of that; I believe the server logs the key once when it is offered and once when the signature is checked, but I did not check the source.) After the cleanup, no namespace, no `veth`, no `deploy` user and no listener on 2222 were left, and the real `sshd` was `active`.

**What the results mean.**

- (a) The command that **ran** was **`uptime -p`**, not `cat /etc/shadow`: the forced command wins (Lab 4).
- (b) A connection from `10.77.0.9` **times out**: the packet is dropped by the firewall, before `sshd` ever sees it. The firewall decides by source address; `sshd` could not have told the difference.
- (c) From the allowed address, user `ubuntu` is **refused by sshd**: `AllowUsers`. **Two layers, two different failures:** a timeout means the network layer dropped the packet; `Permission denied` means the packet reached `sshd`.
- Counters: **2** packets matched the accept rule (the SYNs of the two connections that passed the firewall: the `deploy` login and the `ubuntu` attempt) and **3** reached the end (the SYN from `10.77.0.9` plus its retransmissions during the 3-second timeout; my reading, not captured).

</details>

---

## 7. Where this shows up in minibox

Commit `46feebd`. minibox has no SSH, and it does **not** install firewall rules: the networking of module 7 stops at the **bridge**. The README leaves the firewall part to the user.

| Concept | Where | What it shows |
|---|---|---|
| The NAT rule | [`README.md` lines 61-66](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/README.md#L61): `sudo iptables -t nat -A POSTROUTING -s 10.200.0.0/24 ! -o minibox0 -j MASQUERADE` | A **netfilter rule** typed by hand: in the `nat` table's `POSTROUTING` hook, packets from the container network that do not leave through the bridge get the host's address (module 7, Lab 7). This is a rule of the kind in section 3, in the older `iptables` spelling, which the `nf_tables` backend (Lab 5) turns into nftables |
| Forwarding | the line before it in the README: `sudo sysctl -w net.ipv4.ip_forward=1` | Lab 5 showed forwarding `0` by default |
| The bridge | `NET_BRIDGE "minibox0"` and `NET_PREFIX 24`, [`src/minibox.c` L36-37](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L36); created in `net_setup_host`, [L1142](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L1142) | A virtual switch in the host's network namespace, with `10.200.0.1/24`; Lab 6's `veth` pair, built by minibox through netlink instead of `ip` |
| Containers behind the host's rules | `eth0` of the container is plugged into that bridge (`veth_create`, `link_set_master`) | The host's firewall sees container traffic at the `input` hook (to the host) and the `forward` hook (through it). If `ufw` is enabled on a machine that runs minibox with `--net`, I would expect its default policy to block the forwarded traffic; I did not test minibox with `ufw` on |
| The test that talks to the host | [`tests/run.sh` line 165](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/tests/run.sh#L165): `nc -w2 10.200.0.1 9000` from the container | A container connects **to the host** over the bridge: the same direction as Lab 6's last test, and it would fail with a default-drop firewall that lacks a matching rule |
| Why a container needs no `sshd` | minibox runs one command and attaches its terminal | `sshd` is for logging into a machine that **keeps running**; a container is usually entered with the runtime's own exec mechanism (such as `docker exec`, which uses `setns` from module 8). I did not examine how Docker does it |

---

## 8. Review questions

**1. A user connects to a server for the first time and ssh shows a fingerprint. What is it, why does ssh show it, and what happens on the next connection if the server presents a different one?**

*Answer:* A hash of the server's public host key. ssh shows it so that the user can check that the connection reached the right machine (trust on first use); once accepted, it is stored in `~/.ssh/known_hosts`. On a later connection a different key triggers the `REMOTE HOST IDENTIFICATION HAS CHANGED` warning and a refusal (Lab 3, step 6): either the server was reinstalled or someone is impersonating it.

**2. How does public-key authentication prove who is connecting without sending a secret?**

*Answer:* The client signs data from the session with the private key, which stays on the client machine; the server checks the signature with the public key it has in `authorized_keys`. The server learns that the client holds the private key without receiving it (RFC 4252, section 7). The signed data includes the session identifier, so a signature cannot be reused in another session.

**3. `ssh alice@host` says `Permission denied (publickey)`, and the key is right. Name three causes and where to look.**

*Answer:* (any three of) the private key file is readable by others (client warns), the home folder or `.ssh` is writable by others (server log: `bad ownership or modes`), the user is not in `AllowUsers` (log), too many keys offered so `MaxAuthTries` is exceeded (`Too many authentication failures`), the public key is not in the right user's `authorized_keys`, the server does not allow the method. **Look in the server log first** (`journalctl -u ssh`), and use `ssh -v` on the client (Lab 3).

**4. A default-drop firewall allows `tcp dport 22` but has no `ct state established,related accept` rule. Logins to the machine over SSH still work. What breaks, and why?**

*Answer:* Everything the machine starts itself: DNS lookups, `apt update`, a client of another server. The request leaves (the output chain is open), but the reply comes back as an **inbound** packet that no rule allows, so the default policy drops it (Lab 6, the last test). The SSH login itself keeps working in this ruleset because its inbound packets all match the `dport 22` rule and the replies leave through the open output chain. (I tested the outbound case in Lab 6, not a login.)

**5. A rule `tcp dport 80 drop` exists below `tcp dport 80 accept` in the same chain. Which wins? What if the order is reversed? What if it is `counter` instead of `drop`?**

*Answer:* The first matching verdict wins: `accept` first means port 80 is open; reversed, it is closed (Lab 6, order test). `counter` has no verdict, so evaluation continues to the next rule (Lab 6, the reject test).

---

## 9. Sources and what I checked

**Checked by running** in the throwaway VM: every output marked **[RAN]**. After each lab I verified that no extra `sshd`, user, namespace, `veth`, or rule was left, and that the real `sshd` was still `active`. The firewall rules of Labs 6 and 7 and the exercise lived in a network namespace, except Lab 7, which switched `ufw` on for about a minute on the VM itself and then reset it.

**Checked in man pages and standards** (fetched, paraphrased):

- [ssh(1)](https://man.openbsd.org/ssh.1) (host keys, `known_hosts`, `-L`, `-i`, ignoring a private key that others can read), [sshd(8)](https://man.openbsd.org/sshd.8) (the `authorized_keys` format and options, `-t`, `-T`, `-f`, `-D`), [sshd_config(5)](https://man.openbsd.org/sshd_config) (first value wins, `Match`, `AllowUsers`; the helper read about 40 000 of 71 000 characters, so the defaults that I took from its summary (`PermitRootLogin`, `MaxAuthTries`, `X11Forwarding`, `PasswordAuthentication`) I compared with `sshd -T` on the VM wherever the VM showed them), [ssh-keygen(1)](https://man.openbsd.org/ssh-keygen.1), [ssh-agent(1)](https://man.openbsd.org/ssh-agent.1).
- [RFC 4252, section 7](https://www.rfc-editor.org/rfc/rfc4252#section-7): public-key authentication. (RFC 4251 was not read.)
- [nftables manual](https://www.netfilter.org/projects/nftables/manpage.html) (hooks, priority names, policy values, `ct state`, `nft -f`, `nft list ruleset`; the page was truncated, so the details about `limit` and `log` come from a model summary of it and were not all verbatim; I used `limit rate` only in a rule that Lab 6 ran, and I did not use `log`).
- [ufw(8)](https://manpages.ubuntu.com/manpages/noble/man8/ufw.8.html) (`allow`, `default`, `enable`, `status verbose`, `reset`); [Ubuntu server documentation, firewalls](https://ubuntu.com/server/docs/how-to/security/firewalls/) (`ufw` initially disabled).

**Not found:** the helper got a 404 for `ssh-copy-id(1)` at the OpenBSD site, so I did not use that tool; I installed keys by hand. The ufw man page does not say in its text that ufw uses iptables; I show it by running (Lab 7).

**Tried and did not help / mistakes of mine:**

- My first Lab 4 started the HTTP server inside a subshell and killed the wrong PID; a stray server (which I had started) stayed alive until I stopped it by its PID. Fixed.
- The first version of Lab 2's log lines were cut by a `sed` that also ate the first words; removed.
- `ufw reset` leaves 36 empty `ufw-` chains in the kernel; my first Lab 7 left the VM with 170 lines of nft ruleset instead of 0. I added `nft flush ruleset` to the cleanup.
- In Lab 6 my first output cut the error messages at 60 characters (`timed out: Operatio`); I widened the cut.

**Not verified, so treat as background:**

- That `PermitRootLogin without-password` is an old spelling of `prohibit-password`; that `UsePAM yes` is what lets a locked-password account log in with a key.
- How `nc -w` and TCP retransmission produce the counter numbers (2 and 3); I did not capture packets.
- That `nft -f` of a `flush ruleset` file is atomic; what `limit rate ... burst` does beyond the line that `nft list` printed; `nft` logging, the `ingress` hook and the `forward`/`prerouting` rules, which Labs 6 and 7 did not use.
- Fail2ban, certificates for SSH, bastion hosts (`ProxyJump`), agent-forwarding risks, `ssh-copy-id`; cloud security groups; how Docker or Kubernetes install their own rules; the rollback timer actually firing.
- How minibox behaves with `ufw` enabled (not run).
- The exercise's counters and the repeated `Accepted key` line are my reading of the output.

*Next: [Module 13: Troubleshooting](13-troubleshooting.md).*
