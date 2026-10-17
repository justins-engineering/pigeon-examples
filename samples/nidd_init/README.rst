nidd_init
=========

A pigeon over the carrier's Non-IP Data Delivery (NIDD). The device has no IP
path to the platform: its frames leave on a raw socket over a Non-IP PDN on the
APN ``VZWSCEF``, Verizon ThingSpace hands them to the platform, and the
platform's replies come back the same way. There is no TLS and no bearer token.
The SIM authenticates the device to the carrier, and a claim key built into the
firmware binds it to its pigeon and verifies every frame the platform sends.

At boot the device claims its pigeon with ``HELLO``, and the reply carries the
pigeon's target shadow, which the sample applies, and reports when the platform
holds an older version. From then on it
takes a reading every quarter of its wake interval and sends the four as one
frame at each wake. A shadow the platform pushes, or owes the device, is applied
and reported on the connection it arrived on.

The lesson is in ``src/shadow.c``. ``src/main.c`` shows the order the modem
needs: the modem library, then ``pigeon_init()`` while the modem is still
offline (the Non-IP context must exist before the attach, and PSM and eDRX are
written so the attach request carries them), then the NB-IoT attach, then
``pigeon_nidd_start()``.

What you need
-------------

- A Circuit Dojo nRF9160 Feather. Not the nRF9151 Feather: Verizon serves NIDD
  only to modules it supports on its network, and the nRF9151 is not one, so
  the build refuses that board.
- A Verizon SIM on the NIDD price plan, with NB-IoT coverage, provisioned on
  the platform's own ThingSpace account. NIDD is not self-serve: the platform
  takes NIDD traffic only from lines on its account, and only organizations
  enabled for NIDD can create a ``Nidd`` pigeon, so a line on your own
  ThingSpace account never reaches it. Contact PidgeIoT before ordering a SIM.
  The line must not send until ThingSpace reports ``ConfigCreated`` for it.
- A pigeon on the platform whose connector is ``Nidd``, created with the
  modem's IMEI in an organization enabled for NIDD. The sample logs the IMEI
  at boot (``NIDD: modem IMEI``), so a first boot without a pigeon is one way
  to read it.
- The pigeon's claim key: 32 lowercase hex characters, returned once when the
  pigeon is created and again at every token refresh.
- A signing key for the build, which includes MCUboot. Generate one with
  ``imgtool keygen -k <path> -t ecdsa-p256``, keep it outside the tree and
  export ``PIGEON_BOOT_SIGNATURE_KEY_FILE=<path>`` in every build shell.
  Unset, the build warns and signs with a key anyone can forge.

Configure
---------

Write ``samples/nidd_init/prj.local.conf``; it is git-ignored and merged on top
of every other configuration file::

  CONFIG_PIGEON_NIDD_CLAIM_KEY="<32 lowercase hex characters>"

The build fails unless the key is exactly 32 characters. It is compiled in, so
a token refresh on the pigeon, which mints a new claim key and marks the pigeon
unclaimed, needs a rebuild with the new key. The endpoint, ``nidd://VZWSCEF``,
is the same for every pigeon and is set in ``prj.conf``.

The radio budget
----------------

Verizon asks that a device make at most four radio accesses an hour, uplink and
downlink together. Keeping to that is the application's job: the library sends
only what the application asks for, plus ``HELLO`` at boot. Beyond that it
sends ``HELLO`` again when one drew no reply or the platform asks for it, and
repeats a report the platform lost, each on a connection that is up anyway, so
neither costs a radio access of its own.

- The device wakes every ``telemetry_interval`` seconds of its shadow, 1200 until
  the shadow sets it, and never more often than every 900 seconds: a shorter
  value is raised to 900 and reported as applied. A 20-minute wake leaves one
  access an hour for a pushed shadow.
- Each wake is one frame carrying four readings, ``uptime_s`` and ``reading``,
  the second counting from 1 at every boot so a gap shows a lost reading.
- A reply rides the connection its uplink opened and costs no access of its
  own. The library holds that connection until the reply owed to a ``HELLO`` or
  a shadow report has arrived, then asks for release; after a wake of readings
  alone the network releases it on its own after a few seconds.
- PSM is requested at every boot with a 190-minute periodic TAU and a 60-second
  active time: the modem keeps PSM settings across images, and Verizon NB-IoT
  refused the 30-minute default. The active time is the window in which a
  pushed shadow can page the device.
- eDRX is written off at every boot. A device in eDRX is paged only on its
  paging occasions, and a long cycle can leave the active time with none.

Device logs
-----------

``CONFIG_PIGEON_LOG_UPLOAD`` is on. The library keeps the device's own log
output as Zephyr dictionary records, whole, in a 2048-byte ring, and after each
wake's ``TELEMETRY`` frame that sent it sends one ``LOG`` frame of them on the
same connection (``CONFIG_PIGEON_NIDD_LOG_FRAMES_PER_WAKE``, 1 to 4), so logs
cost no radio access of their own. A frame carries at most 1255 bytes of
records, COBS-encoded so it holds no NUL; what the ring cannot hold between
wakes is dropped and counted in a later ``dropped`` line. The platform stores
each frame as one chunk of ``GET /pigeons/:id/logs``, bills nothing for it, and
drops it while the account is paused.

Decode a chunk as ``docs/device-logs.md`` describes, against the
``log_dictionary.json`` of the build that was flashed
(``build/nidd_init/zephyr/log_dictionary.json``). That file holds the claim
key, a string the image carries. Before sharing the file or uploading it with
``PUT /pigeons/:id/log-dictionary``, run
``scripts/sanitize_log_dictionary.py`` on it, which writes
``log_dictionary.sanitized.json`` with the key replaced. Decoding is keyed by
address and is unaffected.

Firmware updates
----------------

``CONFIG_PIGEON_FOTA`` is on, and the image comes down in NIDD frames: the
device has no IP path, and Verizon refuses a downlink holding two adjacent NUL
bytes, so the platform sends each 1280-byte chunk COBS-encoded in a
``FOTA_CHUNK`` frame. Nothing is pushed. The device asks for a chunk with a
``FOTA_REQ`` and the chunk comes back on that uplink's connection; with no
chunk after 2.5 seconds it asks again, which also keeps the connection up, and
a chunk is taken once whichever copy arrives first. Each chunk lands in
MCUboot's secondary slot as it arrives and the offset is saved, so a reset or a
lost connection resumes where the flash stopped. When the last chunk is in,
the image's SHA-256 is checked against the shadow, MCUboot's signature check
follows at the reboot, and the new image confirms itself once the platform has
answered its ``HELLO``; until then MCUboot reverts it at the next reset.

An update is offered the way the dashboard offers one to any pigeon: upload a
signed image to the flock's firmware catalog and set it as the pigeon's
firmware target, which writes a ``firmware`` object into ``target_config``.
The reply to the device's next uplink carries it. The device then:

- fetches for at most ``CONFIG_PIGEON_FOTA_WINDOW_SEC`` (60) seconds a wake,
  plus the request under way (four sends 2.5 seconds apart with no reply,
  plus any wait to open the connection for them; a retry backoff that would
  end past the window is skipped), before that wake's readings, so the
  readings ride the connection the requests kept up. At about 2.4 seconds a
  chunk a window moves about 25 chunks; this image, about 410 KB, takes about
  13 wakes, four to five hours at the 20-minute interval. Set the window to 0
  for one session per update, about 15 minutes connected: whether Verizon
  counts that as one of its four radio accesses an hour is not settled, so the
  windowed mode is the default.
- holds that wake's readings back while its window runs, by up to about 70
  seconds, more only while a connection opens, or for the whole update with
  the window at 0: the readings and the update share the sample's one
  thread.
- stops when the platform answers ``FOTA_NONE`` naming the image, which it
  does when the target changed or it holds no such image; a newer shadow
  restarts the update.
- stops at once for a target this device cannot take: larger than its slot,
  or with a malformed SHA-256.
- stops after three attempts at one target, a window that moves nothing
  anywhere in the update counting as one, until the shadow is written again
  (the dashboard's "Re-push firmware").

However it stops, the shadow stays unconverged until the new image runs.

The new image reports convergence itself: the old one never reports a target
naming firmware it is not running, so a shadow the bootloader refused stays
unconverged. A config change written during an update is applied at once and
reported at the version the platform already holds, as is the running config
the first time an update is pending in a boot. To stage a test, build the same sample twice with only
``CONFIG_PIGEON_FOTA_CURRENT_VERSION`` changed, both with the board's own
``PIGEON_BOOT_SIGNATURE_KEY_FILE``; flash the first and upload the second
(``build/nidd_init/zephyr/zephyr.signed.bin``), whose version and SHA-256 the
catalog records. A firmware upload cannot be deleted, so upload it once. The
image carries the claim key like the one it replaces, so a token refresh after
the build means rebuilding the image, or it boots unable to claim its pigeon.

Build and flash
---------------

From the ``west-ncs.yml`` topdir, with the Python environment active, over a
J-Link probe::

  west build -p always -d build -b circuitdojo_feather/nrf9160/ns samples/nidd_init
  west flash -d build -r nrfutil --erase --softreset
  pyserial-miniterm /dev/ttyUSB0 115200

What you should see
-------------------

In order, with ``<...>`` standing for this board's own values::

  <inf> pigeon: Transport mapped to NIDD through the carrier: nidd://VZWSCEF
  <inf> pigeon: NIDD: PSM requested
  <inf> pigeon: NIDD: eDRX off
  <inf> pigeon: NIDD: Non-IP on CID 1, APN VZWSCEF
  <inf> main: Attaching over NB-IoT
  <inf> pigeon: NIDD: radio connected
  <inf> pigeon: NIDD: network granted PSM, TAU <seconds> s, active time <seconds> s
  <inf> pigeon: NIDD: modem IMEI <imei>, the id this pigeon is registered under
  <inf> pigeon: NIDD: Non-IP PDN up on CID 1
  <inf> pigeon: NIDD: Non-IP socket open on PDN <id>
  <inf> pigeon: NIDD: sent HELLO, 33 bytes
  <inf> pigeon: NIDD: SHADOW <target> <current>, <n> config bytes
  <inf> shadow: Applied shadow v<target>: telemetry_interval=<seconds>

On modem firmware older than mfw_nrf91x1 2.0.1, such as the nRF9160's
mfw 1.3.7, ``NIDD: this modem refuses SO_KEEPOPEN: -22`` comes once before
the socket opens. Nothing depends on that option.

When the platform holds an older version than the target, the report follows
on the same connection, then its confirmation and the release::

  <inf> pigeon: NIDD: sent SHADOW_REPORT, <n> bytes
  <inf> pigeon: NIDD: STATUS STORED <target>
  <inf> pigeon: NIDD: report v<target> confirmed
  <inf> shadow: Reported shadow v<target>
  <inf> pigeon: NIDD: requested radio release

Each wake then prints ``Flushed 4 telemetry reading(s) in one batch`` after
``NIDD: sent TELEMETRY``, followed by ``NIDD: sent LOG, <n> bytes``: at the
info level the library's own lines fill the log between wakes, so even a quiet
device sends one every wake, a second uplink on the same connection.
``NIDD: radio connected`` and ``NIDD: radio idle`` bracket every connection,
which is how the console shows the radio budget being kept.

Troubleshooting
---------------

- The build fails naming ``CONFIG_PIGEON_NIDD_CLAIM_KEY``: the key is missing
  from ``prj.local.conf`` or is not 32 characters. Naming the network mode: the
  build must stay NB-IoT.
- ``CONFIG_PIGEON_NIDD_CLAIM_KEY must be 32 lowercase hex characters`` at boot,
  and the modem powers off: the key has the right length but is not lowercase
  hex. Paste it exactly as the dashboard shows it.
- ``NIDD: claim key refused``: the firmware carries an old key, usually after a
  token refresh. Billable sends stop until the next boot; rebuild with the
  pigeon's current key.
- ``NIDD: account paused``: the account's free allowance is spent. Billable
  sends are held for the time the notice names, and the newest readings stay
  buffered meanwhile.
- ``NIDD: dropped a <n>-byte frame whose tag did not verify``: a frame signed
  with a key other than the one built in, which the device ignores. After a
  token refresh it is the platform's own notice, signed with the new key: the
  platform stores nothing this firmware sends, and a restart on it ends in
  ``NIDD: claim key refused``. Rebuild with the new key.
- ``NIDD: dropped SHADOW v<n>: its <n>-byte config exceeds
  CONFIG_PIGEON_SHADOW_CONFIG_MAX - 1``: the dashboard saved a target larger
  than this build keeps, 319 bytes by default. The device stays on the target
  it has, and every wake draws the same frame again until a smaller save
  replaces it.
- ``Shadow v<n> report unconfirmed: reporting again at the next wake``: the
  platform's confirmation did not arrive within
  ``CONFIG_PIGEON_NIDD_REPLY_WAIT_SEC``. One that arrives later still counts;
  if none does, the next wake reports again, on the connection it opens anyway.
- No attach for half an hour after a run of resets: the modem's reset-loop
  protection. Let the device power its modem off before a reset or a reflash,
  as the sample does before every reboot.
- ``NIDD: PSM request failed``: the modem refused the requested timers, and
  the library turned PSM off so that a push can still reach the device; see
  ``CONFIG_LTE_PSM_REQ_RPTAU`` and ``CONFIG_LTE_PSM_REQ_RAT`` in ``prj.conf``.
- ``NIDD: network did not grant PSM`` as the modem powers off or leaves the
  network: with no network there is no grant to report. Nothing was refused.
- ``FOTA: attempt budget spent``: three attempts at one target failed or moved
  nothing. Write the shadow again to allow three more.
- The device comes back on the old image after ``FOTA: firmware <v> staged;
  rebooting into it``: MCUboot refused the image, almost always because it was
  signed with a key other than the one this board's bootloader holds.

Next steps
----------

``nidd_probe`` checks the carrier's half of NIDD on its own, with no pigeon:
the attach, the Non-IP PDN and every downlink as hex. Start there when this
sample never reaches ``NIDD: SHADOW``.
