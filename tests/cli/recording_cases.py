# SPDX-License-Identifier: AGPL-3.0-or-later
"""Generates temporary WAV and Guitar Pro 7-8 (.gp) recording fixtures for
CLI integration tests in cases/recording.toml.
"""

from __future__ import annotations

import math
import pathlib
import struct
import sys
import wave
import zipfile


def write_sine_wav(path: pathlib.Path, frequency_hz: float, seconds: float,
                   sample_rate: int = 48000, amplitude: float = 0.35) -> None:
    frames = int(round(seconds * sample_rate))
    samples = bytearray()
    step = 2.0 * math.pi * frequency_hz / float(sample_rate)
    for i in range(frames):
        val = int(round(32767.0 * amplitude * math.sin(step * float(i))))
        val = max(-32768, min(32767, val))
        samples += struct.pack("<h", val)
    with wave.open(str(path), "wb") as wav:
        wav.setnchannels(1)
        wav.setsampwidth(2)
        wav.setframerate(sample_rate)
        wav.writeframes(bytes(samples))


def write_embedded_gp(path: pathlib.Path, wav_bytes: bytes) -> None:
    gpif = """<?xml version="1.0" encoding="utf-8"?>
<GPIF>
  <Score><Title><![CDATA[Embedded Backing Test]]></Title></Score>
  <BackingTrack>
    <Name><![CDATA[Backing]]></Name>
    <AssetId>0</AssetId>
    <Enabled>true</Enabled>
    <PlaybackState>Default</PlaybackState>
    <ChannelStrip>
      <Parameters>0 0 0 0 0 0 0 0 0 0 0 0 0.6</Parameters>
    </ChannelStrip>
  </BackingTrack>
  <Assets>
    <Asset id="0">
      <EmbeddedFilePath><![CDATA[Assets/backing.wav]]></EmbeddedFilePath>
      <EmbeddedFileStoredPath><![CDATA[Content/Assets/backing.wav]]></EmbeddedFileStoredPath>
    </Asset>
  </Assets>
  <MasterTrack>
    <Tracks>0</Tracks>
    <Automations>
      <Automation>
        <Type>Tempo</Type>
        <Bar>0</Bar>
        <Position>0</Position>
        <Value>120 2</Value>
      </Automation>
      <Automation>
        <Type>SyncPoint</Type>
        <Bar>0</Bar>
        <Position>0</Position>
        <Value><SyncPointValue><Seconds>0.0</Seconds></SyncPointValue></Value>
      </Automation>
      <Automation>
        <Type>SyncPoint</Type>
        <Bar>1</Bar>
        <Position>0</Position>
        <Value><SyncPointValue><Seconds>1.0</Seconds></SyncPointValue></Value>
      </Automation>
    </Automations>
  </MasterTrack>
  <Tracks>
    <Track id="0">
      <Name><![CDATA[Piano]]></Name>
      <Sounds><Sound><MIDI><Program>0</Program></MIDI></Sound></Sounds>
      <Staves><Staff><Properties></Properties></Staff></Staves>
    </Track>
  </Tracks>
  <MasterBars>
    <MasterBar><Time>4/4</Time><Bars>0</Bars></MasterBar>
    <MasterBar><Time>4/4</Time><Bars>1</Bars></MasterBar>
  </MasterBars>
  <Bars>
    <Bar id="0"><Clef>G2</Clef><Voices>0 -1 -1 -1</Voices></Bar>
    <Bar id="1"><Clef>G2</Clef><Voices>1 -1 -1 -1</Voices></Bar>
  </Bars>
  <Voices>
    <Voice id="0"><Beats>0</Beats></Voice>
    <Voice id="1"><Beats>1</Beats></Voice>
  </Voices>
  <Beats>
    <Beat id="0"><Rhythm ref="0"/></Beat>
    <Beat id="1"><Rhythm ref="0"/></Beat>
  </Beats>
  <Rhythms>
    <Rhythm id="0"><NoteValue>Whole</NoteValue></Rhythm>
  </Rhythms>
</GPIF>
"""
    with zipfile.ZipFile(path, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        zf.writestr("Content/score.gpif", gpif.encode("utf-8"))
        zf.writestr("Content/Assets/backing.wav", wav_bytes)


def write_linked_gp(path: pathlib.Path, missing_original_path: str) -> None:
    gpif = f"""<?xml version="1.0" encoding="utf-8"?>
<GPIF>
  <Score><Title><![CDATA[Linked Backing Test]]></Title></Score>
  <BackingTrack>
    <Name><![CDATA[Linked]]></Name>
    <OriginalFilePath><![CDATA[{missing_original_path}]]></OriginalFilePath>
    <Enabled>true</Enabled>
    <PlaybackState>Default</PlaybackState>
  </BackingTrack>
  <MasterTrack>
    <Tracks>0</Tracks>
    <Automations>
      <Automation>
        <Type>Tempo</Type>
        <Bar>0</Bar>
        <Position>0</Position>
        <Value>120 2</Value>
      </Automation>
    </Automations>
  </MasterTrack>
  <Tracks>
    <Track id="0">
      <Name><![CDATA[Piano]]></Name>
      <Sounds><Sound><MIDI><Program>0</Program></MIDI></Sound></Sounds>
      <Staves><Staff><Properties></Properties></Staff></Staves>
    </Track>
  </Tracks>
  <MasterBars>
    <MasterBar><Time>4/4</Time><Bars>0</Bars></MasterBar>
  </MasterBars>
  <Bars>
    <Bar id="0"><Clef>G2</Clef><Voices>0 -1 -1 -1</Voices></Bar>
  </Bars>
  <Voices>
    <Voice id="0"><Beats>0</Beats></Voice>
  </Voices>
  <Beats>
    <Beat id="0"><Rhythm ref="0"/></Beat>
  </Beats>
  <Rhythms>
    <Rhythm id="0"><NoteValue>Whole</NoteValue></Rhythm>
  </Rhythms>
</GPIF>
"""
    with zipfile.ZipFile(path, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        zf.writestr("Content/score.gpif", gpif.encode("utf-8"))


def main(out_dir: str) -> int:
    out = pathlib.Path(out_dir)
    out.mkdir(parents=True, exist_ok=True)
    wav_path = out / "rec-440.wav"
    write_sine_wav(wav_path, 440.0, 2.0)
    gp_path = out / "rec-embedded.gp"
    write_embedded_gp(gp_path, wav_path.read_bytes())
    linked_path = out / "rec-linked.gp"
    write_linked_gp(linked_path, r"C:\Relocated\Folder\rec-440.wav")
    print("wrote recording fixtures")
    return 0


if __name__ == "__main__":
    sys.exit(main(*sys.argv[1:]))
