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


def write_silence_then_sine_wav(path: pathlib.Path, silence: float, tone: float) -> None:
    write_sine_wav(path, 440.0, tone)
    with wave.open(str(path), "rb") as wav:
        params = wav.getparams()
        frames = wav.readframes(params.nframes)
    with wave.open(str(path), "wb") as wav:
        wav.setparams(params)
        wav.writeframes(bytes(2 * int(silence * params.framerate)) + frames)


def write_embedded_gp(
    path: pathlib.Path,
    wav_bytes: bytes,
    *,
    playback_state: str = "Default",
    sync_points: tuple[tuple[int, float, float, int], ...] = ((0, 0, 0, 0), (1, 0, 1, 0)),
    score_note: bool = False,
    repeated: bool = False,
) -> None:
    pins = "".join(
        f"""<Automation><Type>SyncPoint</Type><Bar>{measure}</Bar><Position>{position}</Position>
            <Value><SyncPointValue><BarOccurrence>{occurrence}</BarOccurrence>
            <Seconds>{seconds}</Seconds></SyncPointValue></Value>
            </Automation>"""
        for measure, position, seconds, occurrence in sync_points
    )
    repeat_start = '<Repeat start="true" end="false" count="0"/>' if repeated else ''
    repeat_end = '<Repeat start="false" end="true" count="2"/>' if repeated else ''
    beat_notes = '<Notes>0</Notes>' if score_note else ''
    notes = (
        '<Notes><Note id="0"><Properties><Property name="Midi"><Number>69</Number>'
        '</Property></Properties></Note></Notes>' if score_note else ''
    )
    gpif = f"""<?xml version="1.0" encoding="utf-8"?>
<GPIF>
  <Score><Title><![CDATA[Embedded Backing Test]]></Title></Score>
  <BackingTrack>
    <Name><![CDATA[Backing]]></Name>
    <AssetId>0</AssetId>
    <Enabled>true</Enabled>
    <PlaybackState>{playback_state}</PlaybackState>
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
      {pins}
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
    <MasterBar>{repeat_start}<Time>4/4</Time><Bars>0</Bars></MasterBar>
    <MasterBar>{repeat_end}<Time>4/4</Time><Bars>1</Bars></MasterBar>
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
    <Beat id="1"><Rhythm ref="0"/>{beat_notes}</Beat>
  </Beats>
  {notes}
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
    relative_score_dir = out / "rec-relative"
    (relative_score_dir / "recording-takes").mkdir(parents=True, exist_ok=True)
    write_sine_wav(relative_score_dir / "recording-takes/rec-take.wav", 440.0, 0.6)
    write_sine_wav(relative_score_dir / "rec-take.wav", 220.0, 0.6)
    write_linked_gp(relative_score_dir / "linked.gp", "recording-takes/rec-take.wav")
    write_linked_gp(relative_score_dir / "missing.gp", "missing-takes/rec-take.wav")
    write_embedded_gp(out / "rec-inner-pin.gp", wav_path.read_bytes(),
                      sync_points=((0, 0.5, 0.25, 0),))
    short_path = out / "rec-solo-source.wav"
    write_sine_wav(short_path, 440.0, 0.5)
    write_embedded_gp(out / "rec-solo.gp", short_path.read_bytes(),
                      playback_state="Solo", score_note=True)
    # Two bars played twice, the second time from the fifth second of the take.
    repeat_path = out / "rec-repeat-source.wav"
    write_silence_then_sine_wav(repeat_path, 5.0, 2.0)
    write_embedded_gp(out / "rec-repeat.gp", repeat_path.read_bytes(), repeated=True,
                      sync_points=((0, 0, 0, 0), (0, 0, 5, 1)))
    print("wrote recording fixtures")
    return 0


def measure_peak(path: str, start: str, end: str) -> int:
    with wave.open(path, "rb") as wav:
        if wav.getsampwidth() != 2:
            raise ValueError(f"{path}: expected 16-bit PCM samples")
        first = round(float(start) * wav.getframerate())
        last = round(float(end) * wav.getframerate())
        wav.setpos(first)
        data = wav.readframes(last - first)
        if len(data) != (last - first) * wav.getnchannels() * 2:
            raise ValueError(f"{path}: the requested window was not rendered")
    peak = max(abs(sample) for (sample,) in struct.iter_unpack("<h", data))
    print(f"peak: {peak}")
    return 0


if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "measure-peak":
        sys.exit(measure_peak(*sys.argv[2:]))
    sys.exit(main(*sys.argv[1:]))
