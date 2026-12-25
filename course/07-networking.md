# Module 7: Networking

*About 130 minutes with the labs. Needs: the Ubuntu 24.04 VM, and `tcpdump`, `nftables`, `conntrack`, `netcat-openbsd` and `curl` (`sudo apt-get install -y tcpdump nftables conntrack netcat-openbsd curl`). Builds on modules [1](01-what-a-kernel-is.md) to [6](06-devices-drivers-interrupts.md).*

**By the end you can:**

- explain the layers of networking, and what an IP address, a MAC address, a port, a route and a socket each are
- explain TCP versus UDP, and read a three-way handshake in a packet capture
- read `ip addr`, `ip route`, `ip neigh` and `ss`
- explain how a program talks to the network (the socket system calls) and how tools talk to the kernel (netlink)
- explain network namespaces, veth pairs and bridges, and build a container-style network by hand
- explain forwarding, NAT and connection tracking, and why a container needs NAT to reach the internet
- tell the difference between a port that is closed, one that is dropped by a firewall, and one that is rejected

**Labels.** **[RAN]** means I ran it on Ubuntu 24.04.5, kernel 6.8.0-155-generic, x86-64. Labs 1 to 7 and 10 used the throwaway VM, Labs 8 and 9 the minibox VM. The VM's own address (`10.97.0.16`) and the router's (`10.97.0.1`) are specific to my setup; yours will differ. The lab commands all use their own namespace, ports, addresses and a private firewall table, so they cannot touch your real network settings; I checked the clean-up at the end of Lab 7.

**Safety labels.** Labs 1 to 4 and 6 are **Safe**. Lab 3 and 5 use `sudo` (packet capture; a firewall table). Lab 5 and Lab 7 **change the firewall and forwarding settings temporarily**. Do these in the VM only, never on a machine you are connected to remotely, because a mistake in forwarding or firewall rules can cut you off. Both labs show how to undo every change.

---

## 1. The problem

Two programs on different machines want to exchange data. Between them are cables, radio, switches and routers owned by many people. Problems:

1. **Addressing.** How do you name a machine, and a program on it?
2. **Finding a path.** How does a message cross many networks to reach its destination?
3. **Reliability.** Networks lose, duplicate and reorder messages. A program wants a clean stream of bytes.
4. **Sharing.** One network card must serve fifty programs at once.
5. **Isolation and control.** Who may send what, where? Can a container have its own network?

The answer is a stack of layers, each solving one problem and hiding it from the next layer. The kernel implements most of it.

---

## 2. Layers and addresses

### The layers (the four you need)

| Layer | Job | Names and examples |
|---|---|---|
| **Link** | move a **frame** between two machines on the same local network | Ethernet, Wi-Fi; **MAC addresses** |
| **Internet** (network) | move a **packet** across many networks, hop by hop | **IP**, **ICMP**; **IP addresses**, **routes** |
| **Transport** | deliver data between **programs**; optionally reliably | **TCP**, **UDP**; **ports** |
| **Application** | what the programs say | HTTP, DNS, SSH |

Each layer wraps the data from the layer above with its own header, like envelopes in envelopes. A **frame** contains a **packet** which contains a **segment** (TCP) or **datagram** (UDP), which contains your data. (This four-layer description is general knowledge; the standard teaching model.)

### MAC addresses

A **MAC address** (media access control address) identifies a network card on the local network, such as `52:54:00:83:9d:04`. It is 48 bits, written as 6 hex bytes. It matters only on the local link: routers rewrite it at every hop.

### IP addresses, subnets and CIDR

An **IP address** identifies a machine's interface on the internet layer. IPv4 addresses are 32 bits, written as four numbers, like `10.97.0.16`. A **subnet** is a range of addresses that are directly reachable on one local network. It is written in **CIDR** notation: an address and the number of bits that identify the network. `10.97.0.0/24` means the first 24 bits (`10.97.0`) are the network, and the last 8 bits are free, which gives 256 addresses, `10.97.0.0` to `10.97.0.255`.

Some ranges are **private**: not routable on the public internet. RFC 1918 reserves `10.0.0.0/8` (10.0.0.0 to 10.255.255.255), `172.16.0.0/12` and `192.168.0.0/16` "for private internets". My VM (`10.97.0.16`), minibox's bridge (`10.200.0.1/24`) and the lab network (`10.99.0.0/24`) are all private.

`127.0.0.1` is **loopback**: the machine talking to itself, through the interface `lo`. Nothing leaves the machine.

### Routing

When the kernel has a packet to send, it asks: where does it go next? It consults the **routing table**, a list of rules like "for addresses in this range, send out of this interface, optionally via this gateway". The most specific match wins; the **default route** (`default via ...`) matches everything else. A **gateway** (router) is the next machine that knows more.

From my VM (Lab 1):

```
default via 10.97.0.1 dev eth0 proto dhcp src 10.97.0.16 metric 100
10.97.0.0/24 dev eth0 proto kernel scope link src 10.97.0.16 metric 100
```

Read: addresses in `10.97.0.0/24` are on the local link (`eth0`); everything else goes via the gateway `10.97.0.1`. (`proto dhcp` means the route was learned by **DHCP**, the protocol a machine uses to get an address and gateway from the network automatically. I know `proto kernel`/`proto dhcp` as the route's origin from experience, not from a document I fetched.)

### ARP: from IP to MAC

To send a frame on the local link, the kernel needs the **MAC** of the target's IP. **ARP** (address resolution protocol) asks the local network "who has 10.97.0.1?" and the owner answers with its MAC. The kernel remembers answers in the **neighbor table** (`ip neigh`). `arp(7)` describes ARP as converting between layer-2 hardware addresses and IPv4 addresses on directly connected networks. In Lab 1: `10.97.0.1 dev eth0 lladdr 52:54:00:bb:87:b2 REACHABLE`.

### ICMP

**ICMP** is the layer-3 protocol for errors and diagnostics (`icmp(7)`: "signal error conditions and for diagnosis"). `ping` sends **echo requests** and waits for **echo replies**.

---

## 3. Transport: ports, TCP and UDP

An IP address finds a machine. A **port** (a number from 0 to 65535) finds a program on it. A connection is identified by four things: source address, source port, destination address and destination port. Ports below 1024 are **privileged**: only a process with the capability `CAP_NET_BIND_SERVICE` (or root) can listen on them (`ip(7)`).

### UDP

`udp(7)`: "a connectionless, unreliable datagram packet service". You send a datagram, and it may arrive, not arrive, arrive twice or out of order. In return it is simple and fast, with no setup. Used for DNS queries and streaming where speed matters more than perfect delivery.

### TCP

`tcp(7)`: a reliable, stream-oriented, full-duplex connection between two sockets. "TCP guarantees that the data arrives in order and retransmits lost packets." The program sees a clean stream of bytes. The price is setup, bookkeeping and waiting for retransmissions.

**The three-way handshake.** Before data flows, TCP sets up the connection (RFC 9293, section 3.5: "the procedure used to establish a connection"):

1. Client sends **SYN** ("synchronize": my starting sequence number is X).
2. Server replies **SYN-ACK**: "mine is Y, and I got your X".
3. Client sends **ACK**: "I got your Y".

Then data flows, and each side confirms what it received with acknowledgments. To close, each side sends **FIN**. Lab 3 shows all of it in a real capture.

### Sockets

A **socket** is the program's handle for a network connection. `socket(7)` calls the socket layer "the uniform interface between the user process and the network protocol stacks". A socket is created by the `socket` system call with an **address family** (`AF_INET` for IPv4, `AF_INET6`, `AF_UNIX` for local-only, `AF_NETLINK` for talking to the kernel) and a **type** (`SOCK_STREAM` = TCP-like stream, `SOCK_DGRAM` = datagrams). Then:

| Role | Calls |
|---|---|
| **Server** | `socket` → `bind` (attach to a port) → `listen` (start accepting) → `accept` (get one connection) → `read`/`write` |
| **Client** | `socket` → `connect` → `write`/`read` |

A socket is a file descriptor, like a file (module 5): you `read`, `write` and `close` it. Lab 4 shows the client calls for `curl`.

---

## 4. Names: DNS

People use names (`example.com`), IP stacks use numbers. **DNS** (domain name system) translates. A program calls the **resolver** (a library function such as `getaddrinfo`), which sends a query to a **DNS server** listed in `/etc/resolv.conf` (`resolv.conf(5)`: "nameserver" lines).

On my VM, `/etc/resolv.conf` says `nameserver 127.0.0.53`: a **stub resolver** on the machine itself, run by `systemd-resolved`, which forwards to the real server (`10.97.0.1`, from `resolvectl status`). Lab 1 and Lab 9 show it, and `strace` shows `getent` connecting to `127.0.0.53` port 53. A lookup can return several addresses, including IPv6 ones (`2606:...`), as in the output of Lab 9.

---

## 5. Inside the kernel

### The path of a packet

For a packet sent by a program:

![Diagram: the path of an outgoing packet: socket layer, IP layer, netfilter hooks, link layer, device driver, wire.](images/d7_1.png)

Packets arriving take the path in reverse: the card raises an **interrupt** (module 6), the driver passes the frame up, IP decides "for me?" or "forward", TCP matches it to a socket, and the waiting program wakes up (module 3). I describe the path from the standard design. I did not read the kernel's networking code for this course.

### Netlink: how tools talk to the kernel

How does `ip addr add` change the kernel's tables? Through a special kind of socket: **netlink**. `netlink(7)`: it is "used to transfer information between the kernel and user-space processes". The family used for networking configuration is `NETLINK_ROUTE` (`rtnetlink(7)`: it receives routing and link updates and can modify routes, addresses, link parameters). It covers links, addresses, routes and neighbors. So `ip` is a program that sends netlink messages. Lab 6 shows `ip` opening `socket(AF_NETLINK, SOCK_RAW|SOCK_CLOEXEC, NETLINK_ROUTE)`. minibox does the same, by hand-building the messages (section 9).

(The man pages I fetched do not state that `ip(8)` uses netlink. I show it by observation, in Lab 6.)

### Netfilter, firewall and NAT

**Netfilter** is the kernel framework that lets rules look at, change or drop packets at fixed points, called **hooks**. The nft(8) man page on the VM names the hooks: **prerouting** (all packets entering the system), **input** (packets for this machine), **forward** (packets forwarded to a different host), **output** (packets this machine sends), and **postrouting** (all packets leaving the system). The tool that manages the rules today is **nftables** (`nft`). The older tool is `iptables`; I did not use it here.

![Diagram: the netfilter hooks: prerouting, then input or forward, local program, output, postrouting.](images/d7_2.png)

A rule has a **chain** (a list of rules attached to a hook), a **match** (for example `tcp dport 9`) and an **action** (`accept`, `drop`, `reject`, `counter`, ...). The man page says a chain with a hook is a **base chain**: an entry point for packets from the networking stack. A chain of type `nat` supports prerouting, input, output and postrouting, but not forward. Lab 5 and 7 use one `filter` chain and one `nat` chain.

**Drop versus reject.** Both stop a packet. `drop` silently discards it, so the sender gets no answer and **waits until a timeout**. `reject` sends back an error (for TCP, a reset), so the sender fails **immediately**. A port with no program listening behaves like reject: the kernel itself replies with a reset (Lab 5 shows all three, with timings). This difference explains why "connection refused" and "connection timed out" mean different problems.

**NAT** (network address translation) rewrites addresses in passing packets. The common case is **masquerade**: private machines share one public address. A packet from `10.99.0.2` leaves as `10.97.0.16`. When the reply returns, the kernel rewrites the destination back to `10.99.0.2`. To do that it must remember each flow, using **connection tracking** ("conntrack"): a table of active connections. `conntrack -L` lists them (Lab 7). The kernel docs for the conntrack settings list limits such as `nf_conntrack_max` ("maximum number of allowed connection tracking entries") and long TCP timeouts (established connections 432000 s by default, which is 5 days); the page documents the tunables but does not define conntrack itself.

**Forwarding.** By default a Linux machine does not act as a router: a packet that arrives for some other address is discarded. The setting `net.ipv4.ip_forward` controls it (kernel docs: "Forward Packets between interfaces", default 0). A machine that routes for containers must switch it on.

### Network namespaces, veth pairs and bridges

Module 8 will cover all namespaces. The network one is easy to understand now. A **network namespace** (`network_namespaces(7)`) is a separate copy of the network stack: its own interfaces, IPv4/IPv6 stacks, routing tables, firewall rules, `/proc/net`, and **port numbers**. Two namespaces can both listen on port 80. A new namespace starts with only a loopback interface, which is down. (The man page does not say what a new namespace starts with; I saw it in Lab 8, where the container without `--net` had only `lo`.)

To connect a namespace to the world you need a cable. A **veth pair** (`veth(4)`) is a virtual cable with two ends: packets sent into one end are "immediately received on the other device". You can put one end in the namespace and leave the other on the host. A **bridge** is a virtual switch: it joins several interfaces into one local network, so many containers' host ends can plug into one bridge (like `minibox0`).

The recipe for container networking, then: **namespace + veth pair + addresses and a default route inside + forwarding + NAT**. Lab 7 builds it by hand in six commands, and Lab 8 shows minibox doing it.

### Approaches and trade-offs

- **TCP versus UDP.** TCP: reliable, ordered, connection setup, more overhead and latency. UDP: no promises, minimal overhead. Pick by what the application needs.
- **Routing versus bridging containers.** Putting containers on a **bridge** (a shared local network) is simple and lets them talk to each other directly. Routing each container separately gives more control but more configuration. minibox uses a bridge.
- **NAT versus real addresses.** NAT saves public addresses and hides the inner network. It breaks "who is talking to me?": the server only sees the NAT address. It also requires the kernel to track every connection (memory, limits). I did not measure the cost.
- **`nftables` versus `iptables`.** Same kernel framework (netfilter), newer tool and syntax. (General knowledge; I only used `nft`.)
- **The kernel network stack versus user-space stacks.** Some high-performance systems bypass the kernel's stack. I did not cover or verify that here.

---

## 6. Diagrams

### Layers wrapped around your data

![Diagram: an Ethernet frame: Ethernet header, IP header, TCP header, your data, trailer, grouped by layer.](images/d7_5.png)

### The TCP handshake and a request (from Lab 3)

![Diagram: a TCP handshake and a short HTTP request between a client and a server on localhost.](images/d7_3.png)

### A container's network (what Lab 7 and minibox build)

![Diagram: a container network: a veth pair connects the container to the host, which routes and masquerades to the internet.](images/d7_4.png)

---

## 7. Hands-on labs

Labs 1 to 7 and 10 ran on the throwaway VM; Labs 8 and 9 on the minibox VM.

### Lab 1: What the kernel knows about the network

*Safe.*

```bash
ip -br link; ip -br addr; ip route; ip neigh
head -4 /proc/net/dev
grep -v '^#' /etc/resolv.conf | grep -v '^$'
resolvectl status | grep -E "Current DNS|DNS Servers|Link 2"
cat /proc/sys/net/ipv4/ip_forward /proc/sys/net/ipv4/ip_local_port_range /proc/sys/net/ipv4/ping_group_range /proc/sys/net/ipv4/tcp_syncookies
```

**[RAN]**

```
lo               UNKNOWN        00:00:00:00:00:00 <LOOPBACK,UP,LOWER_UP> 
eth0             UP             52:54:00:83:9d:04 <BROADCAST,MULTICAST,UP,LOWER_UP> 
lo               UNKNOWN        127.0.0.1/8 ::1/128 
eth0             UP             10.97.0.16/24 metric 100 fe80::5054:ff:fe83:9d04/64 
default via 10.97.0.1 dev eth0 proto dhcp src 10.97.0.16 metric 100 
10.97.0.0/24 dev eth0 proto kernel scope link src 10.97.0.16 metric 100 
10.97.0.1 dev eth0 proto dhcp scope link src 10.97.0.16 metric 100 
10.97.0.1 dev eth0 lladdr 52:54:00:bb:87:b2 REACHABLE 
Inter-|   Receive                                                |  Transmit
 face |bytes    packets errs drop fifo frame compressed multicast|bytes    packets errs dr
    lo:   20091     182    0    0    0     0          0         0    20091     182    0   
  eth0: 116573746   67273    0    0    0     0          0         0  3721904   50887    0 
nameserver 127.0.0.53
options edns0 trust-ad
search multipass
Link 2 (eth0)
Current DNS Server: 10.97.0.1
       DNS Servers: 10.97.0.1
0
32768	60999
1	0
1
```

**How to read it.**

- Two interfaces: `lo` (loopback, `127.0.0.1` and IPv6 `::1`) and `eth0` (my network card, `10.97.0.16/24`, plus an IPv6 link-local address `fe80::...`, which exists only on the local link). `UNKNOWN` for `lo` is normal for a virtual interface. `<BROADCAST,MULTICAST,UP,LOWER_UP>` are interface flags: `UP` means enabled, `LOWER_UP` means a cable (here a virtual one) is connected. I read the flags from output, not from a man page.
- Routes: as explained in section 2. The `ip neigh` line shows the gateway's MAC from ARP, state `REACHABLE`.
- `/proc/net/dev` has packet and byte counters per interface. `eth0` received 116 MB in 67,273 packets. It is where `ip -s link` gets its numbers (my reading).
- `/etc/resolv.conf`: the stub resolver at `127.0.0.53`; the real server is `10.97.0.1`.
- Kernel settings: `ip_forward` is **0** (this machine is not a router); `ip_local_port_range` is `32768 60999` (the range of source ports for outgoing connections); `tcp_syncookies` is 1 (kernel docs: send syncookies when the SYN queue overflows; default 1). `ping_group_range` is `1 0`, an empty range: no group may create the ICMP sockets for unprivileged ping. (The kernel docs I fetched did not list `ip_local_port_range` or `ping_group_range` in the text I could read; the values shown are what my VM printed. The `icmp(7)` page says `ping_group_range` controls who is "allowed to create ICMP Echo sockets", with default `1 0`.)

### Lab 2: A listening socket

*Safe.*

```bash
mkdir -p /tmp/m7 && cd /tmp/m7 && echo "hello from the server" > index.html
python3 -m http.server 8080 --bind 127.0.0.1 >/dev/null 2>&1 &
S=$!; sleep 1
ss -tlnp | grep -E "State|8080"
```

**[RAN]**

```
State  Recv-Q Send-Q Local Address:Port Peer Address:PortProcess                           
LISTEN 0      5          127.0.0.1:8080      0.0.0.0:*    users:(python3 ...)
```

**How to read it.** `ss` (socket statistics) lists sockets. The options: `-t` TCP, `-l` listening only, `-n` numbers not names, `-p` show the process (`ss(8)`). The server is in state `LISTEN` on `127.0.0.1:8080`: it accepts connections only from this machine, since `127.0.0.1` is loopback. Had it bound to `0.0.0.0`, any interface could reach it. A security-relevant detail: **always check which address a service binds to**. `Send-Q` is 5 on a listening socket. That equals Python's default connection backlog, as far as I know; the `ss` man page does not define `Recv-Q` and `Send-Q`, so treat the meaning as background. (Leave the server running for Labs 3 and 4. Lab 4 stops it with `kill $S`.)

### Lab 3: The handshake on the wire

*Needs sudo (packet capture).*

```bash
sudo tcpdump -i lo -n -c 10 "tcp port 8080" > /tmp/m7/dump.txt 2>/dev/null &
D=$!; sleep 1
curl -s http://127.0.0.1:8080/
wait $D
cut -c1-120 /tmp/m7/dump.txt
```

**[RAN]** (the timestamp at the start of each line is removed, and lines are cut)

```
hello from the server
IP 127.0.0.1.42182 > 127.0.0.1.8080: Flags [S], seq 4135407572, win 65495, options [mss 65495,sackOK,TS 
IP 127.0.0.1.8080 > 127.0.0.1.42182: Flags [S.], seq 3546714317, ack 4135407573, win 65483, options [mss
IP 127.0.0.1.42182 > 127.0.0.1.8080: Flags [.], ack 1, win 512, options [nop,nop,TS val 2151347008 ecr 3
IP 127.0.0.1.42182 > 127.0.0.1.8080: Flags [P.], seq 1:78, ack 1, win 512, options [nop,nop,TS val 21513
IP 127.0.0.1.8080 > 127.0.0.1.42182: Flags [.], ack 78, win 511, options [nop,nop,TS val 3054908021 ecr 
IP 127.0.0.1.8080 > 127.0.0.1.42182: Flags [P.], seq 1:186, ack 78, win 512, options [nop,nop,TS val 305
IP 127.0.0.1.42182 > 127.0.0.1.8080: Flags [.], ack 186, win 511, options [nop,nop,TS val 2151347017 ecr
IP 127.0.0.1.8080 > 127.0.0.1.42182: Flags [P.], seq 186:208, ack 78, win 512, options [nop,nop,TS val 3
IP 127.0.0.1.42182 > 127.0.0.1.8080: Flags [.], ack 208, win 511, options [nop,nop,TS val 2151347017 ecr
IP 127.0.0.1.8080 > 127.0.0.1.42182: Flags [F.], seq 208, ack 78, win 512, options [nop,nop,TS val 30549
```

**How to read it.** Each line is one packet: `source > destination: flags, sequence numbers...`.

- **Line 1, `[S]`**: the client (port **42182**, chosen from the local port range of Lab 1) sends **SYN** with its starting number `4135407572`.
- **Line 2, `[S.]`**: the server (port 8080) answers **SYN-ACK**: its own starting number `3546714317`, and `ack 4135407573`, which is the client's number plus one: "I got yours, send me 4135407573 next". The dot after `S` means the ACK flag.
- **Line 3, `[.]`**: the client's **ACK**. The connection is established: three packets, as in RFC 9293 section 3.5.
- **Line 4, `[P.]`**, `seq 1:78`: the client pushes 77 bytes, the HTTP request. (`P` is the push flag, `.` the ACK flag.)
- Lines 5 to 9: the server acknowledges (`ack 78`) and sends 185 bytes of headers (`seq 1:186`), then 22 bytes (`186:208`) which is the text `hello from the server` plus a newline. The client acknowledges each.
- **Line 10, `[F.]`**: the server sends **FIN** to close. I captured only 10 packets, so the rest of the closing is not shown.
- The flag letters (`S`, `.`, `P`, `F`) are `tcpdump`'s notation. I know them from experience; I did not fetch its man page.
- The window sizes (`win 65495`) are huge because this is loopback with a big MTU. I did not investigate `mss` and the options.

### Lab 4: The same thing, as system calls

*Safe. (The server from Lab 2 must still be running, in the same shell.)*

```bash
strace -f -e trace=socket,connect,sendto,recvfrom -o /tmp/m7/st.txt curl -s http://127.0.0.1:8080/ > /dev/null
grep -E "AF_INET|connect|sendto|recvfrom" /tmp/m7/st.txt | grep -v -E "AF_UNIX|AF_NETLINK" | sed -E "s/^[0-9]+ +//" | cut -c1-120
kill $S                 # stop the server from Lab 2
rm -rf /tmp/m7
```

**[RAN]**

```
socket(AF_INET, SOCK_STREAM, IPPROTO_TCP) = 5
connect(5, {sa_family=AF_INET, sin_port=htons(8080), sin_addr=inet_addr("127.0.0.1")}, 16) = -1 EINPROGRESS (Operation n
sendto(5, "GET / HTTP/1.1\r\nHost: 127.0.0.1:"..., 77, MSG_NOSIGNAL, NULL, 0) = 77
recvfrom(5, "HTTP/1.0 200 OK\r\nServer: SimpleH"..., 102400, 0, NULL, NULL) = 207
```

**How to read it.** This is the client side of the packets in Lab 3:

- `socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)` makes the socket (file descriptor 5): IPv4, TCP.
- `connect(...)` returns `EINPROGRESS`: curl uses a non-blocking socket, so the call starts the handshake and returns at once ("operation now in progress"). The kernel does the SYN/SYN-ACK/ACK exchange by itself.
- `sendto(..., 77)` sends the HTTP request: **77 bytes**, which is the `seq 1:78` in the capture. `recvfrom(...) = 207` reads the reply: 185 + 22 = **207 bytes**, again matching the capture.
- The program never sees SYN, ACK or sequence numbers. The kernel's TCP implementation does it all. That is the point of the layers.

### Lab 5: Refused, dropped or rejected

*Needs sudo. Changes the firewall temporarily: one private table, deleted at the end.*

```bash
TIMEFORMAT="  took %R s"
echo "closed port, nothing in the way:"; time nc -zv -w 3 127.0.0.1 9 2>&1 | tail -1
sudo nft add table inet lab
sudo nft add chain inet lab input '{ type filter hook input priority 0 ; }'
sudo nft add rule inet lab input tcp dport 9 counter drop
echo "same port, firewall DROPs:"; time nc -zv -w 3 127.0.0.1 9 2>&1 | tail -1
sudo nft flush chain inet lab input
sudo nft add rule inet lab input tcp dport 9 counter reject with tcp reset
echo "same port, firewall REJECTs with a TCP reset:"; time nc -zv -w 3 127.0.0.1 9 2>&1 | tail -1
sudo nft list ruleset
sudo nft delete table inet lab
```

**[RAN]**

```
closed port, nothing in the way:
nc: connect to 127.0.0.1 port 9 (tcp) failed: Connection refused
  took 0.006 s
same port, firewall DROPs:
nc: connect to 127.0.0.1 port 9 (tcp) timed out: Operation now in progress
  took 3.006 s
same port, firewall REJECTs with a TCP reset:
nc: connect to 127.0.0.1 port 9 (tcp) failed: Connection refused
  took 0.003 s
table inet lab {
	chain input {
		type filter hook input priority filter; policy accept;
		tcp dport 9 counter packets 1 bytes 60 reject with tcp reset
	}
}
```

**How to read it.**

- **No listener:** the kernel answers the SYN with a reset: `Connection refused`, in **6 ms**.
- **Firewall `drop`:** the SYN is silently discarded. `nc` waits its full 3-second limit (`-w 3`) and reports `timed out`. Without the `-w`, a real program waits much longer. (The default limits depend on the program and on kernel settings; I did not measure them.)
- **Firewall `reject with tcp reset`:** the same quick `Connection refused` as with no listener, in 3 ms.
- **What this tells you in practice:** "refused" means the packet reached a machine that said no (closed port, or a reject rule). "Timed out" means the packet vanished: a drop rule, a wrong route, a machine that is down. This is the first question to ask in network debugging (module 13).
- The final `nft list ruleset` shows the rule with its counter: `packets 1 bytes 60`: the rule saw one packet (the SYN), 60 bytes. The chain is `type filter hook input` with `policy accept`: anything that does not match a rule is allowed.
- The table was deleted: `nft list tables` is empty afterwards (see Lab 7's last line).

### Lab 6: Tools talk netlink

*Safe.*

```bash
strace -e trace=socket ip -br link 2>&1 | grep -E "socket\(AF_NETLINK" | head -2
```

**[RAN]**

```
socket(AF_NETLINK, SOCK_RAW|SOCK_CLOEXEC, NETLINK_ROUTE) = 3
```

**How to read it.** `ip` opens a `NETLINK_ROUTE` socket (file descriptor 3) to ask the kernel for the list of links. There is no file such as `/proc/something` that `ip` parses: it sends a request and reads a reply on this socket.

### Lab 7: Build a container network by hand

*Needs sudo. **Changes the system temporarily**: a namespace, a veth pair, `ip_forward`, a NAT table. All removed at the end. VM only. The VM needs outbound ping (check: `ping -c1 1.1.1.1`).*

```bash
echo "orig ip_forward=$(cat /proc/sys/net/ipv4/ip_forward)"
sudo ip netns add red
sudo ip link add vh0 type veth peer name vr0
sudo ip link set vr0 netns red
sudo ip addr add 10.99.0.1/24 dev vh0; sudo ip link set vh0 up
sudo ip netns exec red ip addr add 10.99.0.2/24 dev vr0
sudo ip netns exec red ip link set vr0 up; sudo ip netns exec red ip link set lo up
sudo ip netns exec red ip route add default via 10.99.0.1
sudo ip netns exec red ip -br addr; sudo ip netns exec red ip route
sudo ip netns exec red ping -c2 -W2 10.99.0.1            # the host end of the cable
sudo ip netns exec red ping -c2 -W2 1.1.1.1              # 1: forwarding off, no NAT
sudo sysctl -q -w net.ipv4.ip_forward=1
sudo ip netns exec red ping -c2 -W2 1.1.1.1              # 2: forwarding on, no NAT
sudo nft add table ip natlab
sudo nft add chain ip natlab post '{ type nat hook postrouting priority 100 ; }'
sudo nft add rule ip natlab post ip saddr 10.99.0.0/24 oifname "eth0" counter masquerade
sudo ip netns exec red ping -c2 -W2 1.1.1.1              # 3: forwarding + NAT
sudo conntrack -L | grep icmp
sudo nft delete table ip natlab
sudo ip netns exec red ping -c2 -W2 1.1.1.1              # 4: NAT removed
# clean up
sudo ip netns del red; sudo sysctl -q -w net.ipv4.ip_forward=0
```

(In my run I also captured packets on both `vh0` and `eth0` during step 3, with `sudo tcpdump -i vh0 -n -c 2 icmp` and `sudo tcpdump -i eth0 -n -c 2 icmp and host 1.1.1.1`, started in the background just before the ping. They are not in the block above, to keep it short.)

**[RAN]**

```
orig ip_forward=0
lo               UNKNOWN        127.0.0.1/8 ::1/128 
vr0@if6          UP             10.99.0.2/24 fe80::ac61:f5ff:feb3:cce/64 
default via 10.99.0.1 dev vr0 
10.99.0.0/24 dev vr0 proto kernel scope link src 10.99.0.2 
--- ping the host end:
2 packets transmitted, 2 received, 0% packet loss, time 1039ms
--- 1: forwarding OFF, no NAT, ping 1.1.1.1:
2 packets transmitted, 0 received, 100% packet loss, time 1059ms
--- 2: forwarding ON, no NAT:
2 packets transmitted, 0 received, 100% packet loss, time 1026ms
--- 3: forwarding ON + masquerade:
2 packets transmitted, 2 received, 0% packet loss, time 1002ms
seen on vh0 (before NAT):
IP 10.99.0.2 > 1.1.1.1: ICMP echo request, id 5686, seq 1, length 64
IP 1.1.1.1 > 10.99.0.2: ICMP echo reply, id 5686, seq 1, length 64
seen on eth0 (after NAT):
IP 10.97.0.16 > 1.1.1.1: ICMP echo request, id 5686, seq 1, length 64
IP 1.1.1.1 > 10.97.0.16: ICMP echo reply, id 5686, seq 1, length 64
		ip saddr 10.99.0.0/24 oifname "eth0" counter packets 1 bytes 84 masquerade
icmp     1 29 src=10.99.0.2 dst=1.1.1.1 type=8 code=0 id=5686 src=1.1.1.1 dst=10.97.0.16 type=0 code=0 id=5686 mark=0 use=1
--- 4: NAT removed again:
2 packets transmitted, 0 received, 100% packet loss, time 1059ms
=== cleanup
lo eth0 
forward=0 nft tables: 0 netns: 0
```

(The `---` and `===` lines come from `echo` commands in my script. The `ip link del vh0` I ran at the end printed `Cannot find device "vh0"`, because deleting the namespace had already removed the pair.)

**How to read it.**

- **Setup.** The namespace `red` has `lo` and `vr0` (`10.99.0.2/24`), a default route via `10.99.0.1`. In `vr0@if6`, the `@if6` is, as I read it, the interface number of the other end of the cable (the host side). I did not look this up.
- **Ping to the host end works**: the veth cable and the addresses are right. Round trip under a millisecond (I cut the `rtt` lines from the table above; the ping showed 0.077 to 0.472 ms).
- **Step 1, forwarding off:** 100% loss. The host received the packet for `1.1.1.1` and, not being a router, discarded it.
- **Step 2, forwarding on, but no NAT:** still 100% loss. The packet is forwarded out of `eth0` with source `10.99.0.2`, a private address that the internet cannot route back to. (My reading of the failure; I did not capture the packets in step 2.)
- **Step 3, with masquerade:** it works. The two captures show the same ICMP request (same `id 5686`) with different source addresses: `10.99.0.2` before NAT (on `vh0`), `10.97.0.16` after NAT (on `eth0`). The reply comes back to `10.97.0.16` and is translated back to `10.99.0.2`. The conntrack entry records both views of the same flow: `src=10.99.0.2 dst=1.1.1.1 ... src=1.1.1.1 dst=10.97.0.16`.
- **The counter** on the masquerade rule is `packets 1` although I sent two pings. Only the first packet of a flow is matched by the NAT rule; the later packets follow the conntrack entry. That is the standard behaviour of netfilter NAT, and the counter agrees with it, but I did not look for a document saying so.
- **Step 4:** remove the rule and the ping fails again.
- **Cleanup check:** forwarding back to 0, no nft tables, no namespaces. Only `lo` and `eth0` remained.

### Lab 8: minibox `--net`, from both sides

*Needs sudo and minibox. VM only.*

```bash
cd ~/minibox
sudo ./build/minibox run --net ./rootfs /bin/sleep 8 > /tmp/n.out 2>&1 &
sleep 3
grep "network:" /tmp/n.out
ip -br addr show minibox0; ip -br link | grep mbh
HP=$(grep -o "pid on the host: [0-9]*" /tmp/n.out | grep -o "[0-9]*$")
echo "host=$(readlink /proc/self/ns/net) container=$(sudo readlink /proc/$HP/ns/net)"
wait; rm /tmp/n.out
echo "--- with --net:"
sudo ./build/minibox run --net ./rootfs /bin/sh -c 'ip addr | grep -E "^[0-9]+:|inet "; ip route; ping -c1 -W2 10.200.0.1 | grep received; cat /proc/sys/net/ipv4/ping_group_range'
echo "--- without --net:"
sudo ./build/minibox run ./rootfs /bin/sh -c 'ip addr | grep -E "^[0-9]+:|inet "; ip route; echo routes-above; ping -c1 -W1 10.200.0.1 2>&1 | tail -1'
echo "host ping_group_range=$(cat /proc/sys/net/ipv4/ping_group_range)"
```

**[RAN]** (minibox's own `[parent]`/`[child]` status lines are filtered out of the container runs; lines cut at 110 characters. The first block comes from one run, the two container blocks from two more, so their addresses differ.)

```
[parent] network: container 10.200.0.47, host end mbh39796 on bridge minibox0 (10.200.0.1)
minibox0         UP             10.200.0.1/24 fe80::686a:caff:febf:4a8
mbh39796@if2     UP             ca:40:23:52:c0:89 <BROADCAST,MULTICAST
host=net:[4026531840] container=net:[4026532221]
--- with --net:
1: lo: <LOOPBACK,UP,LOWER_UP> mtu 65536 qdisc noqueue state UNKNOWN qlen 1000
    inet 127.0.0.1/8 scope host lo
2: eth0@if129: <BROADCAST,MULTICAST,UP,LOWER_UP,M-DOWN> mtu 1500 qdisc noqueue state UP qlen 1000
    inet 10.200.0.174/24 scope global eth0
default via 10.200.0.1 dev eth0 
10.200.0.0/24 dev eth0 scope link  src 10.200.0.174 
1 packets transmitted, 1 packets received, 0% packet loss
0	2147483647
--- without --net:
1: lo: <LOOPBACK,UP,LOWER_UP> mtu 65536 qdisc noqueue state UNKNOWN qlen 1000
    inet 127.0.0.1/8 scope host lo
routes-above
ping: sendto: Network unreachable
host ping_group_range=1	0
```

(The first time I ran this, I used `ip -br addr` inside the container. The container's BusyBox `ip` does not know `-br`, and printed its usage text, so I switched to plain `ip addr`. The `[RAN]` output above is from the corrected run.)

**How to read it.**

- **Host side.** minibox made a bridge `minibox0` (`10.200.0.1/24`) and a veth end named `mbh<pid>` for this container. The container's address is `10.200.0.2 + (pid mod 250)`: the source has `2 + (unsigned)getpid() % 250` at [line 1341](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L1341). I did not check the arithmetic against this particular run.
- **Different namespace.** The two `net:[...]` numbers differ: the container has its own network namespace (module 8 explains these identifiers).
- **Inside, with `--net`:** `lo` and `eth0` (the container end of the veth pair), an address in `10.200.0.0/24`, a default route via the bridge, and a working ping to the bridge. `ping_group_range` is `0 2147483647` inside, while the host's is `1 0`. minibox writes it ([line 1215](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L1215)) so that an unprivileged `ping` works without `CAP_NET_RAW`. The two different values also show that this setting is per network namespace; I inferred that from the values, not from a document.
- **Inside, without `--net`:** the container still has its **own** namespace (the `CLONE_NEWNET` flag is always set) and so it has **only `lo`**. Ping says `Network unreachable`: there is no route. A new network namespace starts empty.

### Lab 9: How minibox talks to the kernel

*Needs sudo and minibox.*

```bash
cd ~/minibox
sudo strace -f -qq -e trace=socket -o /tmp/ns.txt ./build/minibox run --net ./rootfs /bin/true > /dev/null 2>&1
grep "AF_NETLINK" /tmp/ns.txt | sed -E "s/^[0-9]+ +//" | sort | uniq -c
sudo rm -f /tmp/ns.txt
grep -n -E "ping_group_range|NETLINK_ROUTE|AF_NETLINK" src/minibox.c | head -6
```

**[RAN]**

```
      2 socket(AF_NETLINK, SOCK_RAW|SOCK_CLOEXEC, NETLINK_ROUTE) = 3
477:     * no other netlink kinds. AF_NETLINK is for "ip addr" and similar: reading only,
488:                          SCMP_A0(SCMP_CMP_EQ, AF_NETLINK), SCMP_A2(SCMP_CMP_EQ, NETLINK_ROUTE));
1004:    kernel.nl_family = AF_NETLINK;
1019:    return socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_ROUTE);
1215:    if (write_file("/proc/sys/net/ipv4/ping_group_range", "0 2147483647") == -1)
```

**How to read it.** A whole `--net` run opens exactly **two** netlink sockets, both `NETLINK_ROUTE`: one in the parent (the host side: bridge, veth, addresses) and one in the child (the container side: address, route). The same family that `ip` uses in Lab 6. minibox builds the messages itself, with no `ip` command and no library. The lines from the source show that the seccomp filter allows `AF_NETLINK` only for `NETLINK_ROUTE`, and the comment says why: changing anything through it needs `CAP_NET_ADMIN`, which minibox dropped (module 9).

### Lab 10: Names

*Safe.*

```bash
getent hosts example.com | head -2
resolvectl query example.com | head -4
strace -f -e trace=connect -o /tmp/dns.txt getent hosts example.com > /dev/null
grep "53)" /tmp/dns.txt | sed -E "s/^[0-9]+ +//" | cut -c1-110
```

**[RAN]**

```
2606:4700:10::6814:179a example.com
2606:4700:10::ac42:93f3 example.com
example.com: 172.66.147.243                                 -- link: eth0
             104.20.23.154                                  -- link: eth0
             2606:4700:10::ac42:93f3                        -- link: eth0
             2606:4700:10::6814:179a                        -- link: eth0
connect(3, {sa_family=AF_INET, sin_port=htons(53), sin_addr=inet_addr("127.0.0.53")}, 16) = 0
```

**How to read it.** The name `example.com` has two IPv4 and two IPv6 addresses. `getent hosts` prints the IPv6 ones first. The `strace` shows the program making a socket `connect` to `127.0.0.53` port **53** (DNS): the local stub resolver of `/etc/resolv.conf`. The program does not talk to the real DNS server itself.

---

## 8. Where this shows up in minibox

Commit `46feebd`. Phase 6 of the project is networking. The code is a small, readable implementation of Lab 7.

| Concept | Where | What it shows |
|---|---|---|
| A private network namespace | `CLONE_NEWNET` in the flags at [line 1344](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L1344) | Every container gets its own network stack, empty (Lab 8, without `--net`). |
| A netlink socket | `nl_open` at [line 1017](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L1017): `socket(AF_NETLINK, SOCK_RAW \| SOCK_CLOEXEC, NETLINK_ROUTE)` | The same call that `ip` makes (Lab 6). The helpers `nl_*` run from line 937 to 1017. |
| The bridge | `bridge_create`, [line 1028](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L1028) | The virtual switch `minibox0`. |
| The veth pair | `veth_create`, [line 1047](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L1047) | One end stays on the host, the other moves into the container's namespace (like `ip link set vr0 netns red` in Lab 7). |
| Bringing links up, adding addresses and routes | `link_up` ([1080](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L1080)), `addr_add` ([1093](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L1093)), `route_default` ([1110](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L1110)) | The `ip addr add`, `ip link set up` and `ip route add default` of Lab 7, done through netlink. |
| Host and container halves | `net_setup_host` ([1142](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L1142)) and `net_setup_child` ([1189](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L1189)) | The parent builds the host half before telling the child to go (module 2's `child_main` waits on a pipe), and the child configures its own half. |
| Unprivileged ping | `write_file("/proc/sys/net/ipv4/ping_group_range", "0 2147483647")` at [line 1215](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L1215) | Allows ping without `CAP_NET_RAW`, in the container's own namespace only. This write happens inside `net_setup_child`, before `mask_proc` locks `/proc/sys` (module 5). |
| Restricted sockets | the seccomp socket rules at [lines 475-489](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L477) | `socket()` is allowed for `AF_UNIX`, `AF_INET`, `AF_INET6`, and for `AF_NETLINK` only with `NETLINK_ROUTE` (I read this in the source; module 9 covers the filter). |

What minibox does **not** do: it does not turn on forwarding or NAT for you. Reaching the internet from the container needs the commands of Lab 7 (steps with `ip_forward` and a masquerade rule), which the README documents as optional and manual. It also uses IPv4 only.

---

## 9. Review questions

**1. Name the layers and say what addresses each one uses.**

*Answer:* Link: MAC addresses, moving frames on one local network. Internet: IP addresses and routes, moving packets across networks. Transport: ports, TCP or UDP, delivering data to programs. Application: names and protocols such as DNS, HTTP and SSH.

**2. Describe the three-way handshake, and show where it is in Lab 3.**

*Answer:* Client sends SYN with its starting sequence number, server replies SYN-ACK with its own number and the acknowledgment (client's number plus one), client sends ACK. In Lab 3: packets 1 to 3, `[S]`, `[S.]` and `[.]`. After that, data (`[P.]`) flows.

**3. A client says "connection refused" in 5 ms, another says "timed out" after 2 minutes. What does each tell you?**

*Answer:* "Refused": the packet reached a host that answered with a reset: nothing is listening on that port, or a firewall rule rejects it. "Timed out": no answer at all: a firewall drops the packet, the route is wrong, or the host is down. Lab 5 produced both on the same port by changing only the firewall action.

**4. Why does a container on a private network need both `ip_forward=1` and a masquerade rule to reach the internet?**

*Answer:* Forwarding makes the host route packets from the container's interface to its own uplink; without it, the host discards them (Lab 7, step 1). But the forwarded packet still has a private source address that the internet cannot route back (step 2). Masquerade rewrites the source to the host's address and uses connection tracking to rewrite the reply back (step 3).

**5. How does `ip addr add` change the kernel's network configuration, and how does minibox do the same thing?**

*Answer:* Through a netlink socket (`AF_NETLINK`, `NETLINK_ROUTE`): the tool sends a message to the kernel and reads the answer. `ip` does this (Lab 6), and minibox builds the netlink messages itself (the `nl_*` helpers, `addr_add`, `route_default`) without using `ip` (Lab 9).

---

## 10. Practical exercise

**Goal:** give a namespace its own web server, reach it from the host, and understand firewalling, using what you built.

**Do this** (in the VM):

1. Create a namespace `blue` with a veth pair, `10.98.0.1/24` on the host side and `10.98.0.2/24` inside. Check with `ping` from the host to `10.98.0.2`.
2. Inside `blue`, start a web server on port 8080: `sudo ip netns exec blue python3 -m http.server 8080 --bind 10.98.0.2`. From the host, `curl http://10.98.0.2:8080/`. Then check that `127.0.0.1:8080` on the host does **not** answer. Which namespace feature explains it?
3. With `nft`, add a table with an `inet` filter chain on hook `input` and a rule that drops TCP port 8080 from `10.98.0.0/24`. Predict, then check: what does `curl --max-time 3` report: refused or timed out? Change `drop` to `reject with tcp reset`, and predict again.
4. List `ss -tlnp` inside the namespace (`sudo ip netns exec blue ss -tlnp`). What local address is shown?
5. Clean up everything: stop the server, delete the table, delete the namespace.

<details>
<summary>Solution (try first)</summary>

I did not run this exact exercise (it is built from Labs 5 and 7, which I ran). So read the answers as predictions based on those labs, and verify them.

1. The commands are those of Lab 7, with `blue`, `vh1`/`vr1` and the `10.98.0.0/24` addresses, and no default route or NAT needed (the host and the namespace talk directly).
2. `curl http://10.98.0.2:8080/` returns the directory listing. `curl http://127.0.0.1:8080/` on the host should fail with `Connection refused`: the server runs in `blue`'s network namespace, which has its own loopback and its own ports (`network_namespaces(7)`: port numbers are isolated). That is the same effect as Lab 8 without `--net`.
3. A rule on the host's `input` chain only sees traffic **addressed to the host**. The server runs in another namespace, so traffic to `10.98.0.2` is not "input" on the host: it crosses the veth into `blue`. The rule would therefore not match, and curl would still work. To block it you either put the rule in the `blue` namespace's own firewall (`sudo ip netns exec blue nft ...`), where it is local `input`, or use a rule that matches this traffic on the host's `output` hook (it leaves the host towards `10.98.0.2`). With the rule in `blue`: `drop` should give a `timed out` after 3 seconds, and `reject with tcp reset` an immediate `Connection refused`, as in Lab 5. I did not test the placement of the rule, so check it.
4. `ss -tlnp` should list `10.98.0.2:8080`, the address the server bound to.
5. `sudo ip netns pids blue` shows the processes still in the namespace (I did not run it); stop the server, `sudo nft delete table inet <name>`, `sudo ip netns del blue`.

</details>

---

## 11. Sources and what I checked

**Checked by running** on the VMs: every output marked **[RAN]**. The firewall tables, namespaces, veth pairs and the forwarding setting were restored and checked: `ip_forward` back to 0, no `nft` tables, no namespaces, no leftover `mbh` interfaces. The web server was stopped and `/tmp/m7` removed.

**Checked on man7.org and in RFCs** (fetched pages, paraphrased):

- [socket(7)](https://man7.org/linux/man-pages/man7/socket.7.html): the uniform interface between user processes and protocol stacks. It does not mention `AF_NETLINK`.
- [tcp(7)](https://man7.org/linux/man-pages/man7/tcp.7.html): reliable, ordered, full-duplex stream. The handshake and backlog detail came from a truncated read, so I used RFC 9293 for the handshake instead.
- [udp(7)](https://man7.org/linux/man-pages/man7/udp.7.html), [ip(7)](https://man7.org/linux/man-pages/man7/ip.7.html) (privileged ports below 1024, `CAP_NET_BIND_SERVICE`; it does not mention `ip_forward`), [icmp(7)](https://man7.org/linux/man-pages/man7/icmp.7.html) (`ping_group_range` default `1 0`), [arp(7)](https://man7.org/linux/man-pages/man7/arp.7.html) (it does not describe `ip neigh`).
- [netlink(7)](https://man7.org/linux/man-pages/man7/netlink.7.html), [rtnetlink(7)](https://man7.org/linux/man-pages/man7/rtnetlink.7.html): neither page says that `ip(8)` uses netlink; I show it in Lab 6.
- [network_namespaces(7)](https://man7.org/linux/man-pages/man7/network_namespaces.7.html), [veth(4)](https://man7.org/linux/man-pages/man4/veth.4.html), [ip-netns(8)](https://man7.org/linux/man-pages/man8/ip-netns.8.html). The first does not say what a new namespace contains.
- [ss(8)](https://man7.org/linux/man-pages/man8/ss.8.html): the options; it does not define `Recv-Q` and `Send-Q`. [resolv.conf(5)](https://man7.org/linux/man-pages/man5/resolv.conf.5.html).
- [RFC 1918](https://www.rfc-editor.org/rfc/rfc1918): private address blocks. [RFC 9293 section 3.5](https://www.rfc-editor.org/rfc/rfc9293#section-3.5): the three-way handshake.
- The local `nft(8)` man page on the VM: hook names and which chain types support which hooks.

**Checked in kernel documentation:**

- [ip-sysctl](https://docs.kernel.org/networking/ip-sysctl.html): `ip_forward` (default 0), `tcp_syncookies` (default 1), `tcp_fin_timeout`. The text I could read did not include `ip_local_port_range` or `ping_group_range`.
- [nf_conntrack sysctl](https://docs.kernel.org/networking/nf_conntrack-sysctl.html): `nf_conntrack_max`, `nf_conntrack_count`, timeouts. It documents tunables but does not define connection tracking.

**Tried and blocked:** the two `nftables` wiki pages (netfilter hooks, and NAT) returned a bot-challenge page instead of content. I did not try to get around it. I used the `nft(8)` man page on the VM for the hook names, and the observation in Lab 7 for NAT behaviour.

**Not verified, so treat as background:**

- The four-layer model, frame/packet/segment naming, how ARP and DHCP work beyond what `arp(7)` says, `proto dhcp`/`proto kernel`, interface flag meanings.
- The path of a packet through the kernel (standard design; I did not read the code).
- `tcpdump` flag letters; the meaning of `Send-Q` on a listening socket; what `mss` and the TCP options do.
- That only the first packet of a flow hits a NAT rule (consistent with the counter in Lab 7; not documented in anything I fetched).
- That step 2 of Lab 7 fails because the private source cannot be routed back (I did not capture it).
- Default connect timeouts of real programs; the cost of NAT and conntrack; `iptables` versus `nftables` history; user-space network stacks.
- Whether `ping_group_range` is per-network-namespace (inferred from two values).
- That a rule on the host's `input` hook does not see traffic to a namespace (exercise answer 3: a prediction, not tested).

*Next: [Module 8: Namespaces and cgroups](08-namespaces-and-cgroups.md).*
