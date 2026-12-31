#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Turn the sounds of a finished aircraft folder into the set that may be published, in place (docs/OWN_SOUNDS.md).

The owner's own aircraft plays FlyByWire's recordings, Laminar's A330 sound bank and private announcements. Nobody gave
permission to pass these on, so a package for others must not hold them. This removes them and puts in what the source tree
has instead: our computed controls and systems (sounds/own), the call-outs that the owner supplied, silent placeholders for
the announcements. sounds/ORIGIN.txt then says for every group what it is, from whom and under which licence.

    python3 tools/public_sounds.py <aircraft folder>            convert (a second run changes nothing)
    python3 tools/public_sounds.py <aircraft folder> --check    only look: exit status 0 when nothing private is left

--without-voices leaves out the call-outs and warnings that the owner supplied as well, because nobody knows who recorded
them: the aircraft then speaks with the alert voices of the X-Plane it runs in, and with the computer's voice for the rest.
The files of the provider manifest get their new checksums, so tools/validate_aircraft.py is content afterwards.
The private recordings are known here by checksums alone; --fingerprints <files or folders> prints those of new ones.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import shutil
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import avionics_provider as provider  # noqa: E402
import silence_xplane_alerts as alerts  # noqa: E402
import silence_xplane_engine_sounds as engines  # noqa: E402

SOURCE = Path(__file__).resolve().parents[1]
PLUGIN = "plugins/A380XAvionics/sounds/"
ORIGIN = "sounds/ORIGIN.txt"
SOUND_LIST = "sounds/extra/A380X-XP12.snd"        # our own text; the installer adds the bank of the player's X-Plane
LIST_IN_USE = "fmod/A380X-XP12.snd"               # its copy beside the bank
FOLDERS = (PLUGIN + "fbw", "fmod")                # nothing else in them is ours
FILES = (PLUGIN + "FBW_SOUNDS_README.txt",)
OURS_IN_COCKPIT = ("cavalry_charge.wav", "seatbelt_chime.wav")   # computed; the other files there are the owner's
AUDIO = (".wav", ".pcm", ".mp3", ".ogg", ".flac", ".aif", ".aiff", ".m4a", ".aac", ".wem", ".bnk", ".pck", ".bank", ".fsb")
ANNOUNCEMENTS = (
    "pa_welcome_aboard", "pa_boarding_complete", "pa_safety_demonstration", "pa_cabin_crew_preparation", "pa_doors_closing",
    "pa_flight_information", "pa_landing_preparation", "pa_final_approach", "pa_diversion", "pa_medical_emergency",
    "pa_after_landing", "pa_after_landing_2", "purser_welcome", "purser_descent", "purser_safety_demonstration", "reply_yes",
    "reply_all_ears", "reply_affirm", "reply_boarding_complete", "reply_good_day", "reply_door_not_opened",
    "reply_false_alert",
)
# SHA-256 of the samples (of the whole file where there are none), the first 16 digits. A copy with another name or another
# header is found as well; one that was converted is not, but it is then a sound that this tool does not know, and says so.
PRIVATE = {
    "FlyByWire's": """
    00caeda3ad56b7cc 01475c78279958e9 01862f3f10588195 01aabaf5de6ee15b 02cbcd3a61a2dde4 030057306764ae3a 04f7102eb42bccbd
    0570b64d25c0bc72 05b7b44fb6754439 05ef5ef58c103eb0 05f6ed4e0f00604a 060ab18c9b1b9d46 06aaea15722b83fd 06b7525318a3e57a
    06b7c0ddcda8132b 0829bbd0bb856b49 0840242ff6fbaa9c 089f8cfaf7c80fc3 094fcab3215e7884 0b56f9a9b942e880 0bc6a35befba5bfe
    0bd89d834529d60f 0ca7b680032bf311 0cd9721913baee98 0d7b968b60749918 0f88ff7a4db7fd9a 0f96956b5d29d0ae 103036095e1751e2
    1056218cc9a3aa7d 10c6aeeb96024e28 11772212e6cef244 11b0509ee5978b7e 12e8ddc628978268 138028382d786b92 14db05ac6bdf12b7
    168f9387451e6333 1738ee2b83c66eb5 182d49536583ca09 183967c710081a4a 184c30fc674fc5aa 1860732f3d6caba6 18c2c11899a0f833
    19e7ecfd5a88c89c 1a3ce4b6ba37ece7 1a6bb8a533e9ecc7 1a7b2a057a5558c3 1aaaa524974642b7 1b3aa2a6213debbf 1b4395fac76c5799
    1bdcdeb2750acab4 1c14a986b2fa41ac 1d13e10948fcdd0a 1f28112773cbb615 20a55fd5c4686b97 216fce1344972dfc 2236247d52c4301f
    23c2194f6345837b 244845611e97691e 256bde7c1f199c21 260994338f0169e2 26217b9910258753 26466261501a0105 281c6989b8359fdf
    282b9fc6bf5dc798 290306dabe8a6884 29f796715ac16ded 2a57348845b46e6f 2aebc00b85f9f907 2b0981ab00cee628 2bb6ea2fe96b8846
    2bfaf1b9c8d84272 2cd95b6c2d428cac 2e5346fe99df3436 2ea8abf34557681e 2eb83285d84ad57b 2ec54aa4be876c76 2f8f1ea1e62087fa
    300a5fdd5fd84b15 3063f0aa8e0a4001 3078de72f7c13bc4 30af048aaee7c957 31997decfef79743 323e01910d365720 325f6125bb124cd1
    327860a2fdcf1671 32b26ccef86f4daf 32ec16099bea050b 33c6e08b2ebe3e1e 34237913441e2974 3435a96ff7f103a2 3467c8c354585bc9
    34b1d5eac9c1095b 3577fe7907309743 35f80cfd05871694 360fda5a09b6ca45 367127c55ead54bd 3695c570e8899b03 36c20c85ff6d4c37
    36cd8a86d02051f3 3762dd9c667b1926 39f7f2880fa2bdbb 3a1ab63e6376ceeb 3a38d205c8e29c9d 3c3b16d213188956 3d297b9bdcae5c00
    3d47a1c841745ca1 3e74f2f4a3754493 3fb0492c1a7ae06c 3ff26894ce834149 4042469d68552f3f 40ff5ba1e40c545c 41bbe52767113218
    43595f5980f5b340 43decf6fc1ea48e0 441c053538fba529 444c601e0352d528 44ab2bed7f486cd1 463d852b085f050e 46f586f66a7b27ed
    46fc6804b292cd58 4803daf06606906a 49596a718c26f4dc 495b4e18df5288fd 49f18c44b6c77537 4a1516ab34523807 4b3073f604e3905a
    4b80b15dfa520e2e 4be5caa1bbb36336 4c6bf434be82fedb 4c82b948d0243fee 4d5360dbbd3419d2 4dfe83713eb01b08 5209965992501d06
    526bbf54cbebdd18 52e1553e48073f7e 5323a1dd2ace4c84 539e05bf6957d12b 53fdb101e56e05aa 5563a0af495c7dc9 5571a268bcb7be1b
    56333bd9ae499b88 56a23d5605836210 5993ba58814426b5 5a165aa0922342e6 5aca41ca4e645539 5b0bb2201059724b 5b7c25ee87c4bac2
    5b9abe8309263ae4 5bd3c0f23aa3001a 5d8dda388421134e 5e144b2376f6169f 5e1738daf0c5a08e 5ee709a2e33764f8 5f53d859a171c021
    5f7e34698ceaa29d 5fe0bfb1020c8952 6287575c37a49a6b 62b7ef415a498072 63749ce5b4f6befe 63a1656b6c740611 65a7dedd32bd0a12
    66e2985639c0cdd0 675c3be03bc718f3 678076b6c3cfee3b 6794fa609df4dfb9 67a370fd96504d3a 6895061f87af2598 68ec0e0379ffdcb8
    69d538048365ae4b 69feae23744d6224 6a01e298c2d9b3b2 6a3e65e3146f6050 6a66e41ac1a791e5 6a7416774689a4df 6b0c5bc23983fcdc
    6b66c228991f602f 6c3384c5797f1310 6c3b58cd17d7f5c0 6c74789731728c8c 6d32346e08d5d882 6de1d57b01b9a885 6e0bb826c0deb80f
    6eaefc6b64ee84cd 6ed195efe5fea698 6f92fc3189aaaf1c 6fef1e328800b293 70fab13cd9a8cca8 7190f9516b7dcce6 720ffe07099c38af
    722eb9025cf19fef 72d42b02d33ddb29 73de1760c087aa19 7402c0fe27023089 75380f100e3b54f5 754fbb359009e705 756eb64f5748c47f
    76f3e68f1416ea4b 771cb138c202a350 791cb31dd11932ee 79344c3d1d645a43 7981c5984039919d 7a6cf6cc8b1b1fee 7c427aaec0cc1316
    7c51682df2fae2ac 7ceb217b2e48a34d 7dec1fb920fba2ae 7dfc5f55ff3951c4 7e3f95b3e1bb5496 7e8ade2a6461c51e 7f7cb1678b720a02
    7fd1ca626c240933 803293de004175b8 8062aae84bd164f4 80a382430d3d478f 8146d41689f26898 815c27930d17cec6 81720965b50ec855
    8181441fab06dd20 8199a8d1d0c3d8cd 8202a0bc468ca7e6 824083be75b51894 82632c784c069de4 826f797b00d69fdb 854aef01612ecee4
    8605f6e98023399b 870a1f25430a861c 8717d6bfe18f1112 872f09710426b00c 880955fc22744293 883ab4b910638076 885f784db1a3e74f
    88f60fec137ad579 89445300e8d329bb 899468ada3ce37be 8cca5633148e113d 8df41d2e9e804ef1 8e869f347de1cdbc 8eb884c92311f0fc
    9013c9a43e139d9b 91a1258eb6890079 92091425dcdef1e4 92f062ffb01de09b 9517f7cc187dcfca 95337bd0aa9b745d 954d4e7dc53b59fe
    95ba22ecb9b9fdf3 95dbd9ea1d9d4c05 95e4e0bba636587a 95e5a8acde0e1361 96d897eb3bcfba7a 9703bed8c74f0012 97b2e5e8372e7a9c
    97ee34b6f50ccbca 984f41f608eafcb4 99bb2cb0ca9ee40f 9a07461a3982cc98 9adbd64d1d5ae211 9bd97131ff54ddd4 9be75366dc8707ab
    9becbe901c3ab668 9db4e4c35c7932ba 9de42c4cfeb7d755 9ee0ffff784c2bbc a1c5b8c2cbb36434 a21711f6f8df32e4 a2afe325a05685d2
    a2d59e6662dc2502 a31429b3bdcddaef a32a7adfce5e8b91 a3a384e0cc3f2c3c a3e21375f73821b1 a41802159194a855 a4801b5b3eb74ff3
    a4dabe696ff5a501 a5c8f4264a05a9a9 a607cfb9dabb89f3 a68ff3e382f2b046 a6e416ce8fb6c030 a76feaafffe31148 a7ae6b18fe5a57e5
    a82712639cedd023 a9545a6f14f576b2 a9da4ef4d32d7a54 aa56b6dcbb0c86f0 aa5cd71466713103 aacdb7ed2b824663 ab908e716772ae31
    ab96b6e6e0b1cd4b ac6d04fe7fe76fa7 ac8429a47cec4d83 acc9a6acc2724570 ad7acf0200e4449d ad8834193e14651e adec958390c967de
    adf431e15e309fb3 adfb9e70add621aa afc34cff4895c763 b029f5dc2cd0dbf8 b09e4bf92818410a b1aa6d511625370f b23e0650be7b1d82
    b3561d3f9c69a955 b4256dfb155eb432 b5770642a6062dd4 b5c305a94ab2e07e b5cf99618198ee1f b69b331b489f80b3 b882a55372107659
    b89f2b7bb8a810c9 b940091d4ec0723c b9cd18c8ffae115b b9f09f63d780ab6b ba6a79a0e9a25a2c ba7be33353f5d745 bcf705e1581bddf1
    bdd42632c19cd2ab becf48da6ebd8424 bf822aea53ac12f6 c18f08154efcb26a c28d865a4bcc92bf c2b61fe982d5fc39 c2eca991962e90ef
    c60d3421f16fc96f c6dd485131bc70b1 c70fbaafbb63d158 c7410abbdda931e9 c7900aeaf925405c c7ad8c06802f213b c8ea36f24414613f
    ca0e658b1d00dcd6 caa766a74ea238aa cac1d197825b35c6 cb7033684661b7c4 cc23eb5c3a788bb0 cc5c45b4c6ca5fb2 cf95721133f89969
    d0692ac1767f4cb1 d10bf3de7fc40b09 d274f2d039d89452 d2bed4b0dc9abf91 d2eeb1dcf558c7c4 d2f2c9e53586d277 d2fb8f49f20b39e8
    d502f68411f30c3d d50db26b245e38cf d590568d69b6b68c d5ad43aa739f58dc d68a9764ffb06b2e d6e45dceda32ac70 d75d5d41f49edd9d
    d7db81b590cfc371 d7e5a746a55e4f6b d8aaf45d77460105 d9032d7d6b62fd31 d990e3102241e1f9 d9c9d925551ee1b7 d9e2986f6f032e6a
    da665fec90b754cd dab9394422b08d84 dad0ff583f11ca2b db29cb039752fc26 dbc26d6f85165bc0 dc528db38ba61114 dc552f1c17bbe2cd
    dcfa7d24f84e5383 ddf6674381511574 e0a6f9ff8f051a60 e0cde642682226b6 e1d3fcc95bb0f40d e1ee467316a801b4 e22be0792a98b88f
    e23ffa9fc8b437c5 e482c685020aaf6d e49d9038678b0897 e4a91c48be912cd7 e4ba0259b2d86168 e5633c968c5e65de e5a5654e1d7f1698
    e6943e029189f140 e701d2d78fc4d10e e8ff3f5037f26123 ea107c88340f3bd7 eb5d4ef7d5e3ef31 eba186ae5499f4dd ebc621f94fa50ffa
    ec9012b364992124 ec9b4e67833257f4 ee213edd85617bc6 ee49b8f49e7d444a ee9fd47e9a09ce43 eef951deebfee1b8 efc8a19f358afff0
    efeaf1eba88b7f01 f0393e5f26915e6c f2219b3a365d7337 f230b2fc5bd149fe f274ba916cf54e1b f29689bce163dbc9 f2f7ac948a5823a4
    f3f9a9c5e191812c f4e4d676ae560aa0 f5bfea1e4922c38d f5c0a47149bcc168 f660d1f7795fa342 f6ae781137d8bfcd f75c824b4b5315ff
    f7a52a930f66bb3a f7c207863969770b f8313d5ccc3acd99 f8ce194960660782 f8d44faaa4c95755 f969aad7cbe3878f f9b2e1d0d81c9b20
    fc21bcdcdab166b2 fcdf7aa0061b8500 fdd3518a21db6dce fe721f574d645177 ff36980c34c64b49
    """,
    "Laminar's": """
    0b04bec92b66e5e8 18359cf1b25364a7 3978ff8f5f410c53 7dc11e99f30e180f 86184345d5ca1645
    """,
    "the owner's private announcements": """
    068b4f8cea48c2d5 293507ff5b03f29a 3813a5e51c81e504 3986be09eab54aab 511d2f507e7611b8 52b90705a7e377b9 5720726d48858b12
    5755941d616ba2e6 84f32b3dc34b6c88 86a49801fc19db2f 87c88e2f436bb1fc 98626ea6173bc70d a31d582e94d2ccf8 b9093c25c9d72e75
    c2737b8973a08bb2 c9fccd7a5b778112 d68e5c78d04b7444 dbb874b7a46bf9c7 df09ae3e2d67506c df7fbe455e53b95c e2e5811011706000
    eb5ae063b43e08b5
    """,
    "Apple's system voice": """
    21a256b26c2a248e 6fd9ad8cdf6749fb
    """,
    "a recording of unknown origin": """
    b39684e140681450
    """,
}
KNOWN = {digest: owner for owner, digests in PRIVATE.items() for digest in digests.split()}


def samples(data: bytes) -> bytes:
    """What is heard: the data chunk of a WAV file, else the whole file."""
    if data[:4] == b"RIFF" and data[8:12] == b"WAVE":
        at = 12
        while at + 8 <= len(data):
            size = struct.unpack_from("<I", data, at + 4)[0]
            if data[at:at + 4] == b"data":
                return data[at + 8:at + 8 + size]
            at += 8 + size + (size & 1)
    return data


def fingerprint(data: bytes) -> str:
    return hashlib.sha256(samples(data)).hexdigest()[:16]


def is_silent(data: bytes, name: str) -> bool:
    return (name.endswith(".pcm") or data[:4] == b"RIFF") and not any(samples(data))


def is_audio(path: Path) -> bool:
    """By its name, or by its first bytes when somebody gave it another one."""
    if path.suffix.lower() in AUDIO:
        return True
    with path.open("rb") as file:
        head = file.read(12)
    return head[:4] in (b"OggS", b"fLaC", b"FSB5") or head[:3] == b"ID3" \
        or head[:4] in (b"RIFF", b"FORM") and head[8:12] in (b"WAVE", b"FEV ", b"AIFF", b"AIFC")


def audio_files(root: Path) -> list[Path]:
    found = []
    for top, folders, names in os.walk(root):
        folders.sort()
        found += [path for path in (Path(top, name) for name in sorted(names))
                  if not path.is_symlink() and path.is_file() and is_audio(path)]
    return found


def silent_wav(rate: int = 22050) -> bytes:
    """10 ms of silence: the plugin takes a silent recording for one that is not there."""
    data = b"\0\0" * (rate // 100)
    header = struct.pack("<IHHIIHH", 16, 1, 1, rate, rate * 2, 2, 16)
    return b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVEfmt " + header + b"data" + struct.pack("<I", len(data)) + data


def public_files(source: Path, voices: bool = True) -> dict[str, bytes]:
    """Everything that belongs below the plugin's sounds folder of a public aircraft."""
    base = source / "native/avionics/sounds"
    files = {}
    for path in sorted(base.rglob("*")):
        name = path.relative_to(base).as_posix()
        if path.is_file() and not path.name.startswith(".") and name != "elec_sounds_provenance.json":
            files[PLUGIN + name] = path.read_bytes()
    if not voices:
        for name in files:
            folder, _, file = name.rpartition("/")
            if folder == PLUGIN + "cockpit" and file.endswith(".wav") and file not in OURS_IN_COCKPIT:
                files[name] = silent_wav()
        files[PLUGIN + "cockpit/provenance.json"] = (json.dumps({
            "origin": "Silent placeholders. The aircraft uses the alert voices of X-Plane and the computer's voice instead.",
            "computed": list(OURS_IN_COCKPIT)}, indent=2) + "\n").encode()
    for name in ANNOUNCEMENTS:
        files[f"{PLUGIN}announcements/{name}.wav"] = silent_wav()
    files[PLUGIN + "announcements/provenance.json"] = (json.dumps({
        "origin": "Silent placeholders for the announcements of the flyPad. A recording of your own (PCM16 WAV) may take "
                  "the place of any of them."}, indent=2) + "\n").encode()
    return files


def silent_replacements() -> dict[str, bytes]:
    """X-Plane's own alert, engine and system sounds are silent in this aircraft: the plugin makes them."""
    names = [f"alert/{name}" for name in alerts.ALERTS] + list(engines.SOUNDS + engines.SOUNDS_V2)
    return {f"sounds/{name}.wav": alerts.silent_wav() for name in names}


def origin_text(files: dict[str, bytes], voices: bool) -> str:
    def count(prefix: str) -> int:
        return sum(1 for name in files if name.startswith(PLUGIN + prefix) and name.endswith((".wav", ".pcm")))
    calls = f"{PLUGIN}cockpit, the other {count('cockpit/') - len(OURS_IN_COCKPIT)} files"
    rows = [   # what is where, what it is, from whom (None: made for this aircraft)
        ("Engines, wind", "no file: the plugin computes them while it runs", None),
        (f"{PLUGIN}own, {count('own/')} files", "controls and systems, computed by tools/build_own_sounds.py", None),
        (f"{PLUGIN}elec_*.pcm", "buttons and covers of the ELEC panel, from tools/build_own_sounds.py", None),
        (f"{PLUGIN}thrust_detent_click.wav", "lever detents, computed by tools/build_detent_click.py", None),
        (f"{PLUGIN}cockpit/cavalry_charge.wav", "computed by tools/make_cavalry.py", None),
        (f"{PLUGIN}cockpit/seatbelt_chime.wav", "computed by tools/build_own_sounds.py", None),
        (calls, "call-outs and warnings", "supplied by the owner of this aircraft in November 2026. Who recorded them is not "
         "known,\n    so no licence can be named. Without them the aircraft speaks with the voices of X-Plane")
        if voices else (calls, "silent placeholders for call-outs and warnings", None),
        (f"{PLUGIN}priority_*.pcm, systems/ptu.wav, announcements", "silent placeholders", None),
        ("sounds/alert, sounds/engine, sounds/systems", "silent, to switch off X-Plane's own sounds of these names", None),
        (SOUND_LIST, "a list of names, no sound: the installer adds the A330's sounds from your X-Plane", None),
    ]
    text = ["Where the sounds of this aircraft come from: what, from whom, licence.", ""]
    for name, what, whom in rows:
        text += [name, f"    {what};\n    {whom or 'made for this aircraft, GPL-3.0-or-later'}.", ""]
    text += ["This aircraft holds no sound of FlyByWire Simulations and none of Laminar Research."]
    return "\n".join(text) + "\n"


def installed(root: Path) -> bool:
    """Is this the aircraft that somebody flies? It loses its private sounds here, so work on a copy."""
    return any(parent.name == "Aircraft" and (parent.parent / "Resources/plugins").is_dir()
               for parent in root.resolve().parents)


def put(path: Path, data: bytes) -> int:
    """Writes a new file rather than into the old one, which may be shared with the folder it was copied from."""
    if path.is_file() and not path.is_symlink() and path.read_bytes() == data:
        return 0
    path.parent.mkdir(parents=True, exist_ok=True)
    if path.exists() or path.is_symlink():
        path.unlink()
    path.write_bytes(data)
    return 1


def manifest_rows(root: Path) -> tuple[dict | None, list[dict]]:
    """The provider manifest, and those of its rows whose sound has another checksum now."""
    path = root / provider.MANIFEST
    if not path.is_file():
        return None, []
    document = json.loads(path.read_text(encoding="utf-8"))
    return document, [row for row in document.get("files", []) if str(row.get("path", "")).startswith(PLUGIN)
                      and (root / row["path"]).is_file() and provider.digest(root / row["path"]) != row.get("sha256")]


def problems(root: Path, source: Path = SOURCE) -> list[str]:
    """Why this aircraft must not be published, as far as its sounds go; nothing when it may."""
    found = [f"{name}/ is still there" for name in FOLDERS if (root / name).exists()]
    found += [f"{name} is still there" for name in FILES if (root / name).exists()]
    ours = {fingerprint(data) for data in public_files(source).values()}
    for path in audio_files(root):
        name, data = path.relative_to(root).as_posix(), path.read_bytes()
        owner = KNOWN.get(fingerprint(data))
        if owner:
            found.append(f"{name}: {owner}")
        elif fingerprint(data) not in ours and not is_silent(data, name):
            found.append(f"{name}: not known here, so nobody has said that it may be published")
    for name in (PLUGIN + "own/events.txt", SOUND_LIST, ORIGIN):
        if not (root / name).is_file():
            found.append(f"{name} is missing")
    found += [f"{row['path']}: another checksum than in {provider.MANIFEST}" for row in manifest_rows(root)[1]]
    return found


def convert(root: Path, source: Path = SOURCE, voices: bool = True) -> tuple[int, int]:
    """Returns how many files went and how many came or changed."""
    gone = new = 0
    if (root / LIST_IN_USE).is_file() and not (root / SOUND_LIST).is_file():
        new += put(root / SOUND_LIST, (root / LIST_IN_USE).read_bytes())
    for name in FOLDERS:
        if (root / name).is_dir():
            gone += sum(1 for path in (root / name).rglob("*") if path.is_file())
            shutil.rmtree(root / name)
    for path in [root / name for name in FILES if (root / name).exists()] + \
            [path for path in audio_files(root) if fingerprint(path.read_bytes()) in KNOWN]:
        path.unlink()
        gone += 1
    files = public_files(source, voices)
    for path in [path for path in (root / PLUGIN / "own").rglob("*") if path.is_file()]:   # of an older set
        if path.relative_to(root).as_posix() not in files:
            path.unlink()
            gone += 1
    new += sum(put(root / name, data) for name, data in files.items())
    for name, data in silent_replacements().items():
        path = root / name
        if not path.is_file() or not is_silent(path.read_bytes(), name):
            new += put(path, data)
    new += put(root / ORIGIN, origin_text(files, voices).encode("utf-8"))
    document, rows = manifest_rows(root)
    if document and rows:
        for row in rows:
            row["sha256"] = provider.digest(root / row["path"])
        new += put(root / provider.MANIFEST, (json.dumps(document, indent=2) + "\n").encode("utf-8"))
    return gone, new


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("aircraft", type=Path, nargs="+", help="the folder with the .acf file: a copy, never the installed")
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--check", action="store_true", help="change nothing; exit status 1 while something private is left")
    group.add_argument("--without-voices", action="store_true", help="leave out the owner's call-outs too")
    group.add_argument("--fingerprints", action="store_true", help="print the checksums of these files or folders")
    args = parser.parse_args()
    if args.fingerprints:
        paths = [path for given in args.aircraft for path in (audio_files(given) if given.is_dir() else [given])]
        print("\n".join(sorted({fingerprint(path.read_bytes()) for path in paths})))
        return 0
    if len(args.aircraft) != 1:
        parser.error("one aircraft folder, please")
    root = args.aircraft[0]
    if not any(root.glob("*.acf")):
        sys.exit(f"not an aircraft folder (no .acf): {root}")
    if not args.check:
        if installed(root):
            sys.exit(f"{root.name} is installed in X-Plane and would lose its private sounds: work on a copy")
        gone, new = convert(root, voices=not args.without_voices)
        print(f"{gone} files removed, {new} written")
    found = problems(root)
    for text in found:
        print(text)
    print(f"{len(found)} reasons not to publish these sounds" if found else
          f"nothing private left: {len(audio_files(root))} sound files, all ours, the owner's call-outs or silent")
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main())
