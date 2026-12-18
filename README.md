# AES67 Linux Daemon

AES67 Linux Daemon is a Linux implementation of AES67 interoperability standard used to distribute and synchronize real time audio over Ethernet.
See [https://en.wikipedia.org/wiki/AES67](https://en.wikipedia.org/wiki/AES67) for additional info.

# Status

![Daemon tests status](https://github.com/bondagit/aes67-linux-daemon/actions/workflows/daemon-tests.yml/badge.svg?branch=master)

![WebUI release status](https://github.com/bondagit/aes67-linux-daemon/actions/workflows/release.yml/badge.svg)

# Introduction

The daemon is a Linux process that uses the [Merging Technologies ALSA RAVENNA/AES67 Driver](https://bitbucket.org/MergingTechnologies/ravenna-alsa-lkm/src/master) to handle PTP synchronization and RTP streams and exposes a REST interface for configuration and status monitoring.

The **ALSA AES67 Driver** implements a virtual ALSA audio device that can be configured using _Sources_ and _Sinks_ and it's clocked using the PTP clock.
A _Source_ reads audio samples from the ALSA playback device and sends RTP packets to a configured multicast or unicast address.
A _Sink_ receives RTP packets from a specific multicast or unicast address and writes them to the ALSA capture device.

A user can use the ALSA capture device to receive synchronized incoming audio samples from an RTP stream and the ALSA playback device to send synchronized audio samples to an RTP stream.
The binding between a _Source_ and the ALSA playback device is determined by the channels used during the playback and the configured _Source_ channels map. The binding between a _Sink_ and the ALSA capture device is determined by the channels used while recoding and the configured _Sink_ channels map.

The driver handles the PTP and RTP packets processing and acts as a PTP clock slave to synchronize with a master clock on the specified PTP domain.  All the configured _Sources_ and _Sinks_ are synchronized using the same PTP clock.

The daemon communicates with the driver for control, configuration and status monitoring only by using _netlink_ sockets.
The daemon implements a REST interface to configure and monitor the _Sources_, the _Sinks_ and PTP slave. See [README](daemon/README.md) for additional info.
It also implements SAP sources discovery and advertisement compatible with AES67 standard, mDNS sources discovery and advertisement compatible with Ravenna standard and NMOS sources discovery using the configured NMOS query server.

A WebUI is provided to allow daemon and driver configuration and monitoring. The WebUI uses the daemon REST API and exposes all the supported configuration paramaters for the daemon, the PTP slave clock, the _Sources_ and the _Sinks_. The WebUI can also be used to monitor the PTP slave status and the _Sinks_ status and to browse the remote SAP and mDNS sources.

## License ##

AES67 daemon and the WebUI are licensed under [GNU GPL](https://www.gnu.org/licenses/gpl-3.0.en.html).

The daemon uses the following open source:

* **Merging Technologies ALSA RAVENNA/AES67 Driver** licensed under [GNU GPL](https://www.gnu.org/licenses/gpl-3.0.en.html).
* **cpp-httplib** licensed under the [MIT License](https://github.com/yhirose/cpp-httplib/blob/master/LICENSE)
* **Avahi common & client libraries** licensed under the [LGPL License](https://github.com/lathiat/avahi/blob/master/LICENSE)
* **Boost libraries** licensed under the [Boost Software License](https://www.boost.org/LICENSE_1_0.txt)
* **Freeware Advanced Audio Coder** licensed under the [LGPL License](https://github.com/knik0/faac?tab=License-1-ov-file)

## Prerequisite ##
<a name="prerequisite"></a>
The daemon and the test have been verified starting from **Ubuntu 18.04** distro onwards for **ARMv7** and **x86** platforms using:

* Linux kernel version >= 4.10.x
* GCC  version >= 7.x / clang >= 6.x (C++17 support required)
* cmake version >= 3.7
* boost libraries version >= 1.65
* Avahi service discovery (if enabled) >= 0.7
* Freeware Advanced Audio Coder (if streamer enabled) libfaac >= 1.30

The following platforms have been used for testing:

A NanoPi NEO2 with Allwinner H5 Quad-core 64-bit Cortex A53 processor.
See [Armbian NanoPi NEO2 ](https://www.armbian.com/nanopi-neo-2/) for additional information about how to setup Ubuntu on this board.

A Mini PC N40 with Intel® Celeron® Processor N4020 , 2 Cores/2 Threads (4M Cache, up to 2.80 GHz).
See [Minisforum N40 Mini PC](https://store.minisforum.com/products/minisforum-n40-mini-pc) and [how to Install Ubuntu on a fanless Mini PC](https://www.youtube.com/watch?v=2djTPJ02xK0).

The [debian-packages.sh](debian-packages.sh) script can be used to install all the packages required to compile and run the AES67 daemon, and the [platform compatibility test](#test).

**_Important_** CPU scaling events could affect daemon streams causing unexpected distortions, see [CPU scaling events and scripts notes](#notes).

**_Important_** Starting from Linux kernel 5.10.x onwards a change in a kernel parameter is required to fix a problem with round robin scheduler causing the latency test to fail, see [Real Time Scheduler Throttling](#notes).

**_Important_** _PulseAudio_ must be disabled or uninstalled for the daemon to work properly, see [PulseAudio and scripts notes](#notes).

## How to build and setup the daemon ##
Install on your target machine (both ARM or X86) an Ubuntu Linux distribution. **NO Virtual machines**. 
The daemon should work on all Ubuntu starting from 18.04 onward, it's possible to use other distros.

When cloning the repository manually, include its required submodules. The
RAVENNA/AES67 driver submodule provides the public headers used by the daemon
(including `driver/RTP_stream_info.h`):

      git clone --recurse-submodules https://github.com/bondagit/aes67-linux-daemon.git

For an existing checkout, run `git submodule update --init --recursive` before
configuring with CMake. The supplied `build.sh` performs this initialization
automatically.

* Install all the required packages by running the script [ubuntu-packages.sh](ubuntu-packages.sh)
* execute the [build.sh](build.sh) script to download and build the driver, the daemon and the WebUI, see [script notes](#notes).
  The script performs the following operations:
  * checkout, patch and build the Merging Technologies ALSA RAVENNA/AES67 module
  * checkout the cpp-httplib
  * build and deploy the WebUI
  * build the AES67 daemon

* edit the daemon configuration file _daemon/daemon.conf_ and change the _interface_name_ parameter to the ethernet network interface you want to use. Ex: _eth0_
* install the driver by executing from the main folder:

      (cd 3rdparty/ravenna-alsa-lkm/driver && sudo insmod ./MergingRavennaALSA.ko)

* start the daemon by executing from the main folder:

      cd daemon
      ./aes67-daemon -c daemon.conf

* use the daemon option _-a_ if you want to bind the daemon HTTP server to another address. For example _-a 0.0.0.0_ to bind the daemon HTTP server to all the local network interfaces.
* open a browser and load the daemon configuration WebUI at http://[your_ip]:8080
* on the WebUI use the Browser tab to see the other ASE67 Sources advertised on the network.
* on the WebUI use the Sinks tab to create a receiver by specifying a remote Source manually or by selecting one of the remote Source discovered (check the Use SDP option to enable this).
* on the WebUI use the Sources tab to create a daemon source
* on the WebUI use the PTP tab to check the status of the daemon PTP slave. Receiving or sending audio via the ALSA RAVENNA device is only possible if the PTP slave status is locked.
* playback on the RAVENNA ALSA device to send audio via a Source, for example for a stereo source use:

      speaker-test -D plughw:RAVENNA -r 48000 -c 2 -t sine
* record from the RAVENNA ALSA device to receive audio via a Sink, for example to record to a file a stereo sink use:

      arecord -D plughw:RAVENNA -c 2 -f cd -d 30 -r 48000 -t wav sink.wav
* to run interoperability tests with other AES67 devices, for example with Dante devices use instructions below.

## Devices and interoperability tests ##
See [Devices and interoperability tests with the AES67 daemon](DEVICES.md)

## Support for NMOS ##
Starting with daemon version 4.0.x, support was added for the NMOS IS-04 Node API and Registration. Additionally, version 4.1.x extended the daemon Browser to support discovering NMOS sources through a Query server via the IS-04 Query API.

To enable NMOS support make sure the daemon parameter _nmos_enabled_ is set to true.

In order to test NMOS consider using the following tools:
 - [NMOS C++ from Sony](https://github.com/sony/nmos-cpp)
 - [Riedel NMOS explorer](https://www.dropbox.com/scl/fo/rglvostkvqz0h3tkzhgvk/AKzUDkdLlPheUGjbIG32gNQ?rlkey=stwvwslccvklmmrhz7eqd8q0s&st=tqyo5f1v&dl=0￼)

In order to build the NMOS C++ clone the repositoy and use the script [nmos-cpp-build.sh](daemon/scripts/nmos-cpp-build.sh) from within the nmos-cpp directory to build the suite.

Once the build is complete, start the NMOS Registry from the checkout directory:

     cd build
     ./nmos-cpp-registry

By default, the registry listens on port 3210, the query sever listens on port 3211 while the NMOS node listens on port 3212.
Search in the logs the addresses and the ports used by the Registry and the Query API:

For example:

```
2026-10-25 14:24:54.385: info: 791eb77f66c0: Registered advertisement for: nmos-cpp_query_192-168-1-17_3211._nmos-query._tcp..
2026-10-25 14:24:54.386: info: 791eb8ff96c0: Registered advertisement for: nmos-cpp_registration_192-168-1-17_3210._nmos-registration._tcp..
2026-10-25 14:24:54.387: info: 791eb9ffb6c0: Registered advertisement for: nmos-cpp_registration_192-168-1-17_3210._nmos-register._tcp..
2026-10-25 14:24:54.390: info: 791ebaffd6c0: Registered advertisement for: nmos-cpp_node_192-168-1-17_3212._nmos-node._tcp..
2026-10-25 14:24:54.391: info: 791ec2bfe6c0: Registered advertisement for: nmos-cpp_system_192-168-1-17_10641._nmos-system._tcp..
```

Download and extract the Riedel NMOS Explorer, then run the start.sh script from its main directory (optional).

Start the daemon and open the WebUI. In the NMOS Config section, verify that the following parameters are set:

```
NMOS Enabled              Yes
NMOS Registry Address     127.0.0.1
NMOS Registry Port        3210
NMOS Query Address        127.0.0.1
NMOS Query Port           3211
NMOS Node Port            3218
NMOS Interface Name       lo
```

You may have to adjust the NMOS Interface, the Registry, the Query addresses to match your local addresses (see above).

Using the daemon WebUI, create a Source and a Sink.

Then open the Riedel NMOS Explorer and verify that both the Source and Sink are correctly discovered and displayed, as shown in the image below (optional).
<img width="1598" height="1038" alt="Screenshot from 2026-08-21 11-36-12" src="https://github.com/user-attachments/assets/4ee621be-4cc0-49c2-94e5-5f71da30d39c" />

## Support for ST-2022-7 ##
Starting from the daemon version 3.0 and driver version 2.0 support for ST-2022-7 was added. 
This feature is automatically enabled when 2 interfaces are configured via the daemon _interface_name_ parameter.
When ST-2022-7 is enabled:
 - the driver's PTP slave receives packets from both interfaces, and a master clock is automatically elected.
 - for a Source, outgoing packets are transmitted through both interfaces.
 - for a Sink, packets are received from both interfaces, and the incoming streams are merged accordingly.
 - AES67 control (SAP and mDNS) runs on all interfaces.

Beginning with daemon version 3.1, both the daemon and the WebUI support specifying a separate address and port for the secondary interface (daemon parameters _rtp_mcast_base_sec_ and _rtp_port_sec_).
When ST-2022-7 is enabled the daemon uses these values for the Sources and advertises the redundant multicast audio flow in the associated SDP file.
For example:

```
v=0
o=- 2831159553 317021570 IN IP4 192.168.1.17
s=Daemon a8c01101 ALSA Source 0
t=0 0
a=group:DUP 1 2
m=audio 5004 RTP/AVP 98
c=IN IP4 239.1.0.1/15
a=source-filter: incl IN IP4 239.1.0.1 192.168.1.17
a=rtpmap:98 L24/48000/2
a=sync-time:0
a=framecount:48
a=ptime:1
a=mediaclk:direct=0
a=clock-domain:PTPv2 0
a=ts-refclk:ptp=IEEE1588-2008:00-1D-C1-FF-FE-50-36-33:0
a=recvonly
a=mid:1
m=audio 5006 RTP/AVP 98
c=IN IP4 239.1.0.1/15
a=source-filter: incl IN IP4 239.1.0.1 192.168.1.18
a=rtpmap:98 L24/48000/2
a=sync-time:0
a=framecount:48
a=ptime:1
a=mediaclk:direct=0
a=clock-domain:PTPv2 0
a=ts-refclk:ptp=IEEE1588-2008:00-1D-C1-FF-FE-50-36-33:0
a=mid:2
```

If a specific RTP address is defined when the Source is created, that address will be used for both the primary and secondary interfaces, replacing the default addresses.

For a Sink, when ST-2022-7 is enabled, the daemon retrieves the audio media redundant multicast flow address and port from the remote Source’s SDP file. If these are not specified the daemon uses the address and port specified for the primary.

The primary audio stream is always transmitted and received via the primary interface, while the redundant audio stream is always transmitted and received via the secondary interface.
A single interface can be configured both as primary and secondary at the same time.

## HTTP Streamer ##
The HTTP Streamer was introduced with the daemon version 2.0 and it is used to receive AES67 audio streams via HTTP file streaming.
Starting from the daemon version 2.2 the Streamer supports live HTTP streaming compatible with [VideoLAN](https://www.videolan.org/).

The HTTP Streamer can be enabled via the _streamer_enabled_ daemon parameter.
When the Streamer is active the daemon starts capturing the configured _Sinks_ up to the maximum number of channels configured by the _streamer_channels_ parameters.
The captured PCM samples are split into _streamer_files_num_ files of _streamer_file_duration_ duration (in seconds) for each sink, compressed using AAC LC codec and served via HTTP.
![Screenshot 2024-06-15 at 15 36 48](https://github.com/bondagit/aes67-linux-daemon/assets/56439183/3341b05e-daed-4541-b0a1-28839d5b9a6b)
The HTTP streamer requires the libfaac-dev package to compile.

When the HTTP Streamer is enabled and one or more _Sinks_ are configured, it's possible to receive a HTTP Live stream encoded using AAC LC at the following URL: _http://[daemon_ip:port]/api/streamer/stream/:sinkId_

Please note that since the HTTP Streamer uses the RAVENNA ALSA device for capturing it's not possible to use such device for other audio captures.

## AES67 USB Receiver and Transmitter ##
See [Use your board as AES67 USB Receiver and Transmitter](USB_GADGET.md)


## Repository content ##

### [daemon](daemon) directory ###

This directory contains the AES67 daemon source code.
The daemon can be cross-compiled for multiple platforms and implements the following functionalities:

* communication and configuration of the ALSA RAVENNA/AES67 device driver
* control and configuration of up to 64 multicast and unicast sources and sinks using the ALSA RAVENNA/AES67 driver via netlink
* session handling and SDP parsing and creation
* HTTP REST API for the daemon control and configuration
* SAP sources discovery, update and advertisement compatible with AES67 standard
* mDNS sources discovery and advertisement (using Linux Avahi) compatible with Ravenna standard
* RTSP client and server to retrieve, return and update SDP files via DESCRIBE and ANNOUNCE methods according to Ravenna standard
* IGMP handling for SAP, PTP and RTP sessions
* Integration with systemd watchdog monitoring (from daemon release v1.6)

See the [README](daemon/README.md) file in this directory for additional information about the AES67 daemon configuration and the daemon HTTP REST API.

The directory also contains the daemon tests in the [tests](daemon/tests) subdirectory.

Daemon tests can be executed via a Docker container by using a fake version of the daemon driver manager.
This was implemented to perfom automated execution of the tests via a GitHub workflow.

To build the Docker image for the daemon regression tests run:

      docker build --progress=plain -f ./Dockerfile.daemon_tests -t aes67-daemon-tests  .

To run the tests:
      
      docker run aes67-daemon-tests

You can also run the regression test on your host, in this case if mDNS via Avahi daemon is enabled make sure the loopback interface is allowed in its configuration file:

      sudo vim /etc/avahi/avahi-daemon.conf

Locate the [server] section, find the allow-interfaces= line and amke sure it contains "lo":

      [server]
      allow-interfaces=lo,eth0

      
### [webui](webui) directory ###

This directory contains the AES67 daemon WebUI configuration implemented using React.
With the WebUI a user can do the following operations:

* change the daemon configuration, this causes a daemon restart
* edit PTP clock slave configuration and monitor PTP slave status
* add and edit RTP Sources
* add, edit and monitor RTP Sinks
* browser remote SAP and mDNS RTP sources

### [3rdparty](3rdparty) directory ###

This directory is used to download the 3rdparty open source.
The [aes67-daemon branch of ravenna-alsa-lkm repository](https://github.com/bondagit/ravenna-alsa-lkm/tree/aes67-daemon) contains the ALSA RAVENNA/AES67 module code plus all the patches applied to it.

 The ALSA RAVENNA/AES67 kernel module is responsible for:

* registering as an ALSA driver
* generating and receiving RTP audio packets
* PTP slave operations and PTP driven interrupt loop
* netlink communication between user and kernel

 The following patches have been applied to the original module:

* integrated patch to check and discard incoming packet exceeding jitter buffer length (from driver version 2.5) see [issue-26](https://github.com/bondagit/ravenna-alsa-lkm/issues/26)
* added support for a Sink RTP SSRC failover, see driver [issue-46](https://github.com/bondagit/ravenna-alsa-lkm/issues/46) and reordered playback packetization to send the period just copied from ALSA, see [pull 45](https://github.com/bondagit/ravenna-alsa-lkm/pull/45) (from driver version 2.4)
* fixed ALSA DMA lifecycle race in capture/playback, see [issue-43](https://github.com/bondagit/ravenna-alsa-lkm/issues/43) and issue related to the usage of soft hrtimer for audio tick on kernels >= 6.15 causing RTP packets emitted in burst, see [issue-39](https://github.com/bondagit/ravenna-alsa-lkm/issues/39) (from driver version 2.3)
* set of patches to improve driver stability and performance, see [367c166](https://github.com/bondagit/ravenna-alsa-lkm/commit/367c1665e8038272514a637ea03799350e8e12a8). Added _audio_cpu_affinity_ module parameter to have the audio timer pinned to a specific CPU (from driver 2.1).
* added support for ST-2022-7 (from driver version 2.0). This version breaks compatibility with the older and requires a new daemon. See [issue 248](https://github.com/bondagit/aes67-linux-daemon/issues/248)
* patch to update the grand master clock ID of the current master clock when it gets updated in the ANNOUNCE messages (from driver version v1.18). See driver [issue 34](https://github.com/bondagit/ravenna-alsa-lkm/issues/34)
* patch to fix the PTP master sync timeout and to have a less restrictive spin lock (from driver version v1.17). See [issue 246](https://github.com/bondagit/aes67-linux-daemon/issues/246)
* patch to fix a kernel warning with Linux Kernel v6.18 and above (from driver version v1.16). See [driver issue 32](https://github.com/bondagit/ravenna-alsa-lkm/issues/32)
* patch to compile with Linux Kernel v6.15 and above (from driver version v1.15)
* patch to properly release the network device, that on some Linux Kernels was preventing device reboot and shutdown (from driver v1.14)
* patch to use ALSA managed buffer allocation and compile with Linux Kernel v6.12 and above (from driver version v1.13)
* patch to compile with Linux Kernel v6.11 and above (from driver version v1.11)
* patch to support sample rates 192Khz and 384Khz (from driver version v1.7)
* patch to compile with Linux Kernel v6.2 and above (from driver version v1.7)
* patch to make the PTP slave status change from locked to unlocked if no announcement messages are received from the Master for more than 5 seconds (from driver version v1.6). See [issue 87](https://github.com/bondagit/aes67-linux-daemon/issues/87).
* patch to fix issue causing the usage of wrong Sources and Sinks buffer offsets in case of reconfiguration or daemon restart (from driver version v1.5). See [issue 55](https://github.com/bondagit/aes67-linux-daemon/issues/55).
* patch to enable the configuration of smaller ALSA buffer sizes to reduce end-to-end latency up to 8ms (from driver version v1.4). See [platform latency test](#latency) and See [issue 53](https://github.com/bondagit/aes67-linux-daemon/issues/53)
* patch to remove unsupported non-interleved access from driver capabilities. This enables compatibility with JACK audio (from driver version v1.3)
* patch to enable the usage of a PTP master clock on the daemon host (from driver version v1.1)
* patch to rework the driver PCM interface and to simplify and unify handling of read-write interlaved and memory mapped access modes
* patch to remove user space transfer handling from convert functions
* patch to add support for AM824 (L32) codec
* patch to initialize playback and capture buffers
* patch to enable mono channel support to playback and capture ALSA devices
* patch to enable direct PCM transfer mode instead of indirect to enable the use of ALSA plugins
* patch to enable independent playback and capture interrupt startup
* patch to disable UDP checksum check for PTP packets
* patch to enable support for ARM 32bit and 64bit platforms
* patch to enable the network loopback device
* patch to compile with Linux Kernel v5

See [ALSA RAVENNA/AES67 Driver README](https://bitbucket.org/MergingTechnologies/ravenna-alsa-lkm/src/master/README.md) for additional information about the Merging Technologies module and for proper Linux Kernel configuration and tuning.

### [systemd](systemd) directory ###

This directory contains systemd configuration files for the daemon.

The daemon integrates with systemd watchdog.

To enable it recompile the daemon with the CMake option _-DWITH_SYSTEMD=ON_

You can install the daemon under _systemd_ by using the script [systemd/install.sh](systemd/install.sh):

    cd systemd
    sudo ./install.sh

Before starting the daemon edit _/etc/daemon.conf_ and make sure the _interface_name_ parameter is set to your ethernet interface.

To start the daemon use:

     sudo systemctl start aes67-daemon

To stop it use:

     sudo systemctl stop aes67-daemon

The daemon requires the _MergingRavennaALSA_ module to run.

You can usally install the module using the following commands:

    cd 3rdparty/ravenna-alsa-lkm/driver
    sudo make modules_install

If this doesn't work because you miss kernel certificate follow the instructions at: 
[No OpenSSL sign-file signing_key.pem](https://superuser.com/questions/1214116/no-openssl-sign-file-signing-key-pem-leads-to-error-while-loading-kernel-modules)

On some distros you may also need to create a module load configuration file with:

    echo 'MergingRavennaALSA' | sudo tee /etc/modules-load.d/MergingRavennaALSA.conf

Finally use the command to load the modules:

    sudo depmod -a

and reboot with:

    sudo reboot


### [test](test) directory ###

This directory contains the files used to run the daemon platform compatibility test on the network loopback interface. The [test](#test) is described below.

## Run the platform compatibility test ##
<a name="test"></a>
Before attempting to use the AES67 daemon on a specific host or board it's highly recommended to run the platform test.
The platform test runs a playback and recording of an RTP session on the loopback network device using the ALSA RAVENNA/AES67 modules and checks that no audio samples get corrupted or lost.
This test can be executed using the [run\_test.sh](run_test.sh) script. See [script notes](#notes).

The script allows a user to test a specific configuration and it can be used to ensure that the daemon will be able to operate smoothly with such config on the current platform.

      Usage run_test.sh sample_format sample_rate channels duration
           sample_format can be one of S16_LE, S24_3LE, S32_LE
           sample_rate can be one of 44100, 48000, 88200, 96000, 176400, 192000, 352800, 384000
           channels can be one of 2, 4, 6, up to 64
           duration is in the range 1 to 10 minutes

For example to test the typical AES67 configuration run:

      ./run_test.sh S24_3LE 48000 2 5

The test performs the following operations:

* check that all the required executables are available
* stop the running daemon instances and remove the ALSA RAVENNA/AES67 module
* compile the test tools under the test folder
* validates the input parameters, prepare the raw input file to be played *./test/test.raw* and the configuration files under the test folder
* stop PulseAudio (if installed). This opens and keeps busy the ALSA playback and capture devices causing problems. See [PulseAudio](#notes).
* install the ALSA RAVENNA/AES67 module
* start the ptp4l as master clock on the network loopback interface
* start the AES67 daemon and create a source and a sink according to the status file created in the test directory
* wait for the Ravenna driver PTP slave to synchronize
* start recording on the configured ALSA sink for the specified period tof time to the raw file *./test/sink_test.raw*
* start playing the test file created *./test/test.raw* on the configured ALSA source
* wait for the recording and the playback to complete
* check that the recorded file contains the expected audio samples sequence
* terminate ptp4l and the AES67 daemon
* print the test result that can be either *OK* or *failed at (location)*


If the test result is OK it means that the selected configuration can run smoothly on your platform.

A 64 channels configuration was successfully tested on the _Mini PC_ with Intel Celeron N4020 processor.

A 24 channels configuration was successfully tested on the _NanoPi NEO2 board_.

If the test reports a failure you may try to stop all the possible additional loads running on the host and repeat it.
If after this the test fails systematically it means you cannot achieve a good reliability with the specified configuration.
In this case you may try to configure a different driver timer basic tick period in the daemon configuration file (parameter *tic\_frame\_size\_at\_1fs* in *test/daemon.conf*).
By default this parameter is set to 48 (1ms latency) and the valid range is from 48 to 480 with steps of 48.
Note that higher values of this parameter (values above 48) lead to higher packets processing latency and this breaks the compatibility with certain devices.

## Run the platform latency test ##
<a name="latency"></a>
The platform latency test can be used to measure the minimum end-to-end latency that can be achieved on a specific platform.

The test is based on the same setup used for the platform compatibility test where a _Sink_ is configured to receive audio samples from a _Source_
 both running on the same device using the network loopback interface.
 
A test application plays audio samples on the RAVENNA playback device and measures the time till the samples are received on the RAVENNA capture device.

The test setup and the end-to-end latency measured are shown in the picture below:

![image](https://user-images.githubusercontent.com/56439183/144990290-c5c94697-b631-4af0-981a-dfea5fc21e9a.png)

The test can be executed using the [run\_latency\_test.sh](run_latency_test.sh) script. See [script notes](#notes).

The script allows a user to test the latency on a specific configuration and it can be used to ensure that a specific ALSA buffer size can be used:

      Usage run_latency_test.sh sample_format sample_rate channels duration frames
           sample_format can be one of S16_LE, S24_3LE, S32_LE
           sample_rate can be one of 44100, 48000, 88200, 96000, 192000, 384000
           channels can be one of 2, 4, 6, up to 64
           duration of the test in seconds
           frames buffer size in frames

The specified buffer size in frames starts from _tic_frame_size_at_1fs_ * 2 (96 by default) in steps of _tic_frame_size_at_1fs_.

For example, to test the typical AES67 configuration for 1 minute and a buffer size of 96 frames run:

      ./run_latency_test.sh S24_3LE 48000 2 60 96
      
If no underrun errors occurred during the test the requested buffer size can be used and the end-to-end latency measured is printed at the end:

      Trying latency 96 frames, 2000.000us, 2.000000ms (500.0000Hz)
      Success
      Playback:
      *** frames = 480096 ***
        state       : RUNNING
        trigger_time: 170.196886
        tstamp      : 0.000000
        delay       : 96
        avail       : 0
        avail_max   : 48
      Capture:
      *** frames = 480000 ***
        state       : RUNNING
        trigger_time: 170.196887
        tstamp      : 0.000000
        delay       : 0
        avail       : 0
        avail_max   : 48
      Maximum read: 48 frames
      Maximum read latency: 1000.000us, 1.000000ms (1000.0000Hz)
      Playback time = 170.196886, Record time = 170.196887, diff = -1
      End to end latency: 3.999 msecs
      Terminating processes ...
      daemon exiting with code: 0

The previous test was run on a _NanoPi NEO2 board_ with Ubuntu distro.

A 64 channels configuration was successfully tested on the _Mini PC_ with Intel Celeron N4020 processor.

A 24 channels configuration was successfully tested on the _NanoPi NEO2 board_.

In case underrun happened the status reported is:

         state       : XRUN
      
and the specified buffer size cannot be used.

**_Important_** Starting from Linux kernel 5.10.x onwards a change in a kernel parameter is required to fix a problem with round robin scheduler causing the latency test to fail, see [Real Time Scheduler Throttling](#notes).

## Run the daemon tests ##
To run daemon tests install the ALSA RAVENNA/AES67 kernel module with:

      sudo insmod 3rdparty/ravenna-alsa-lkm/driver/MergingRavennaALSA.ko

setup the kernel parameters with:

      sudo sysctl -w net/ipv4/igmp_max_memberships=66

make sure that no instances of the aes67-daemon are running, enter the [tests](daemon/tests) subdirectory and run:

      ./daemon-test -p

## Notes ##
<a name="notes"></a>

* All the scripts in this repository are provided as a reference to help setting up the system and run the platform compatibility test.
  They have been tested starting from **Ubuntu 18.04** distros onwards.
* Starting from Linux kernel 5.10.x onwards a change in a kernel parameter is required to fix a problem with round robin scheduler causing the latency test to fail, see [issue 79](https://github.com/bondagit/aes67-linux-daemon/issues/96) and alsa-lib [issue-285](https://github.com/alsa-project/alsa-lib/issues/285).

  Set the total bandwidth available to all real-time tasks to 100% of the CPU with:

      sysctl -w kernel.sched_rt_runtime_us=1000000

  By default this value is set to 95%.

* CPU scaling events could have an impact on daemon streams causing unexpected distortion for a few seconds, see [issue 96](https://github.com/bondagit/aes67-linux-daemon/issues/96).
Before running the daemon make sure you disable CPU scaling events:

  Check if CPU scaling is enabled with:

      cat /proc/sys/kernel/perf_cpu_time_max_percent

  If result is not 0, (it's usually set to 25) set it to 0 with:

      sudo sysctl -w kernel.perf_cpu_time_max_percent=0

  You may also want to review the current CPU scaling governor with (cpu0 in this case):

      cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_governor

  See https://www.kernel.org/doc/Documentation/cpu-freq/governors.txt for dditional info.
* **PulseAudio** can create instability problems.
Before running the daemon verify that PulseAudio is not running with:

      ps ax | grep pulseaudio

  In case it's running try to execute the following script to stop it:

      daemon/scripts/disable_pulseaudio.sh

  If after this the process is still alive consider one of these two solutions and reboot the system afterwards:
  * Uninstall it completely with:

        sudo apt-get remove pulseaudio

  * Disable it by renaming the executable with:

         sudo mv /usr/bin/pulseaudio /usr/bin/_pulseaudio

  Other methods to disable PulseAudio may fail and just killing it is not enough since it gets immediately re-spawned.
