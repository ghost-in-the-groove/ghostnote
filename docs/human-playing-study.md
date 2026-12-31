# Human playing study: what a player does that the score does not say

Date: 2026-12-29. The owner asked for a study, instrument by instrument, of the
small variations a musician makes while playing, and for playback to make them:
"the vibrato of a guitar is not uniform". Playback was also to choose some
articulations by itself, as a drummer goes from the edge of the hi-hat to its
top, and to move very slightly in time, so that it all sounds as human as it
can. This file keeps what was found, what Ghostnote plays with it and what was
left out. The decisions are ADR-0513 (the human touch) and ADR-0514 (smart
articulations); the code is `core::Performer` and `core::pitchLine()`.

## 1. Method and limits

- **Web only**: papers and theses read in full where they could be opened,
  the manuals of the best sampled instruments, teaching pages, and what other
  programs do. Nobody was recorded for this and no set of recordings was
  downloaded.
- **Every figure was read twice**, the second time against its source, by a
  reader trying to prove it wrong. Of 186, 70 held as they were, 37 were
  corrected, 32 turned out to have no measurement behind them and 47 could not be
  checked: the page did not open, or it was common practice with no page to open.
- What has no measurement is the author's choice, always on the quiet side of
  what a listener notices. The tables say which is which: **measured** (someone
  measured players, and we play that or less), **taught** (teachers and makers of
  instruments agree on the direction, the size is ours), **ours**, or **by ear**.
- Measured players are few: one drummer here, seven pianists there. The figures
  say how large such things are, not how everybody plays.
- **The ear has the last word.** A first listening found it good but for quick runs, a
  double kick above all, which sounded out of time: they are even since (section 4).
  Nothing else has been judged.

## 2. Conclusion

1. **Randomness is not what makes a performance human.** What players do has a
   shape: it leans on the beat, a chord is one movement of the hand, a voice
   rises as it climbs. The shape comes back almost the same in every measure
   (a drummer's force at r = 0.92 from one to the next, the time at 0.5 [1]); only
   what is around it is new each time.
2. **The time of a band wanders together.** Listeners preferred deviations that
   drift slowly to ones without memory, with every track moved alike [2]. So there
   is one pulse for the whole song, and each hand strays from it by very little.
3. **Little is enough, and more is worse.** Listeners to funk and swing rated the
   grid as high as what the players did, liked something near 40 % of it a little
   better, and disliked it exaggerated [3]. That is some 6 ms in all, which is what
   is played here: under what professionals were measured to do. Nobody has proved
   that straying in time pleases by itself, which is one more reason for it to be
   small and to be asked for.
4. **The same note must never sound twice alike, nor differ so that it is
   noticed.** Section 3 has the lines not to cross.
5. **Force says more than time.** The largest differences found are of force: of
   7 dB between the beat and the sixteenths of a hi-hat [4].
6. **Vibrato is the least uniform thing there is.** It waits, opens, and no cycle
   lasts or goes as far as the one before. On a guitar, a string pushed across
   the neck only goes up.
7. **What is written wins.** An accent, a velocity or a time set by hand, a
   vibrato, a hi-hat's opening: none is touched. A player fills in what is not
   there.

## 3. What a listener notices

What is under these lines is felt rather than heard, and what is over them reads
as a mistake.

| What | Heard from about | Source |
|---|---|---|
| One stroke out of place among quick, even ones | 6 ms, or 2.5 % of the time between them when that is more | [5] |
| Kick, snare or hi-hat apart from the rest of a groove | 19 to 24 ms | [6] |
| Bass or guitar apart from the rest | 31 to 35 ms | [6] |
| Two parts of a quartet that do not hold together | 8 ms of deviation between them | [7] |
| One piano tone louder than the last | 2.7 to 4.5 steps of velocity | [8] |
| A vibrato at all | 27 cents from bottom to top | [9] |
| A vibrato that changes its rate | 6 % | [9] |

**Sampled instruments cross them by themselves.** They are recorded at a few forces, and
one velocity more can bring the next recording. Measured on a plain melody at mf that
strayed by 4 of velocity at most, the notes of a sampled flute went up by as much as
24 dB, and those of a clarinet and a piccolo by 15. So what a player strays by moves how
loud a note is and never which recording it is, but on drums (ADR-0513): the same flute
then stays between -1.9 and +0.8 dB.

## 4. What every player does

| What | Found | Played | How sure |
|---|---|---|---|
| The pulse drifts | 12 to 21 ms of deviation against a click, slow and without a period (1/f) [2] | one curve for the song, 4 ms, never over 10; it goes by measures, not by seconds. With a part that keeps to the grid, the rest do not drift from it | measured |
| Each stroke strays from it | the intervals of a professional's sixteenths vary by 8.7 ms, each making up for the one before [1]; an expert pianist's by 7.9 [10] | 3 ms, and never over 2.5 times that. The intervals vary by 4 to 5 ms and make up for each other too | measured |
| A quick run is even | a professional strays in it too: the 8.7 ms are of sixteenths at 96 [1]. It is heard, though: 6 ms in one stroke [5], a double kick that is not even [16]. In our first listening a double kick that strayed by a third of what was measured was out of time | under 0.19 s from one stroke to the next, all that strays in time in these tables shrinks with the cube of that time. Of sixteenths at 170 a tenth is left: of 17 000 played by ten instruments none came 3 ms early or late after the one before, nor does the beat a run ends on | by ear |
| Part of it is a habit | time repeats from measure to measure at r = 0.5 [1] | half comes back in every measure, half is new | measured |
| Force strays | 4.1 steps at velocity 75 [10]; half a decibel on a snare [12] | 3 steps, 2 for a bow, breath, a synthesizer, the kick and the backbeat, never over 7 | measured |
| Soft playing is closer together | | under mf all that is done with the force is less, in proportion | ours |
| Force follows the metre | a hi-hat, clearly [4]; an oboe does and a cello does not [13] | +4 on the downbeat, +2 on the middle of the measure, 0, -3 between beats and -4 for quicker notes; half for a bow or a synthesizer, three quarters for breath. 3/8 is one beat, and 5/8 or 7/8 go in pairs of eighths | taught |
| A line rises as it climbs | r = 0.62 between pitch and force in 30 melodies by 20 pianists [14] | a step for every three semitones from the mean of the hand's measure, up or down, 4 at most | measured |
| Nothing before the song, nor before a change of sound | | the first gesture is late rather than cut; at a change of sound the grace of a flam comes before it | ours |

## 5. Drums

| What | Found | Played | How sure |
|---|---|---|---|
| The limbs do not land at once | less on two and four [11] | 1.5 ms between them | ours |
| The backbeat is steadier | less scatter on two and four, in every trio measured [11] | four fifths of the scatter in time, on the beats of the snare | measured |
| The kit follows the metre | played grooves [4] | kick +2, -2 and -8, with 2 more where the measure opens; snare and toms 0, -4 and -8; crashes as written, and so a hat opened between the beats | ours |
| The hand that keeps time leans on the beat | cymbals alone in 231 played grooves: +1.9 dB on two and four, -1.6 on three, -2.6 between beats, -7.3 on the sixteenths [4] | hi-hat and ride +3, -9 and -17, with 4 more on the beats of the snare and 4 less on the others but the downbeat | measured |
| Quick time is shared by two hands | one hand is still at it at 96 a minute [1] | when most of its strokes come under 0.13 s apart, +3, -6, -10 | taught |
| Quick snares beside the backbeat are light | 40 to 60 against 100 to 127, in one maker's grooves [15] | 10 less | taught |
| One hand is stronger | no measurement | 4 less for the left, in runs | taught |
| A fill grows | one example | from -6 to +2, and 4 more on each beat | ours |
| A double kick is even | players complain when it is not [16] | 1 step of force, and in time as any quick run | taught |
| A flam lands on the beat | 30 ms in jazz, 15 to 85 elsewhere [17] | its grace 30 ms before; each stroke of a drag 35 | measured |
| The grace of a flam is lighter | its stick falls from lower | 25 less | ours |
| A backbeat a little late | one famous drummer, by 1.4 % of the beat; others hardly [18]. Listeners liked a kick and a snare best on time [33] | nothing | measured |

## 6. Guitar and bass

| What | Found | Played | How sure |
|---|---|---|---|
| A pick crosses the strings | first to last: six strings 26, 39 and 62 ms by player, four 23 to 42, three 16 to 23 [19] | 9 ms from a string to the next, 33 at most, and a fifth of the time to the next chord at most. A strum that is written, 10 ms; a chord muted on the bridge, 3, and a quick one close to that | measured, ours for the muted |
| The beat is in the middle of a strum | on the third string or so, up or down [19] | the middle of it, whichever way the hand goes; on its first string in a quick run, or the chords would come before the notes between them | measured, ours |
| No strum lasts as long as the last | no figure | 13 %, and a fifth of a step for each inner string | ours |
| Fingers pluck a chord together | 5 to 18 ms [20] | 4.5 ms each, in no order | measured |
| An upstroke is lighter | one of three players did not do so [19] | 3 less for a note, 5 for a strum, and from five strings on, 4 and 8 more on the two low ones it ends on | taught |
| A string stops before it is played again | 18 to 50 ms with the fingers [20] | 25 ms; 10 for a pick, which lands on the string | measured, ours |
| Vibrato | a push across the neck only raises the string [21]; on a classical guitar 2 to 31 cents each side along the string, and 3.6 to 5.4 cycles a second when fast [22]. Nobody has measured an electric in a way that can be used | see section 9 | measured, ours |
| Bends | no measurement of how near they land | they set off and arrive gently, 1.5 cents flat with 3 of deviation, never over 6; on a string bent before it is struck, 4 of deviation, never over 8 | ours |
| A string hammered on and on | no measurement found; a sample library for guitars lets them fade until the next stroke. Ours are 9 to 14 dB under the picked note as recorded, and then level | half a decibel a note from the second, 2.5 at most | ours |
| A pick in a quick run | no measurement found; a stroke of our guitars one recorded force softer has 1.3 dB less from 4 kHz up | that much less, under 0.13 s between strokes; not the first of the run, the last, a mute nor an accent | ours |
| Repeated notes | students' tremolos vary by a quarter of the time between notes [23], which sounds it | 3 ms where they are slow, even where they are quick; the second of each two 3 softer | ours |
| The strings of a chord are not left at once | | 8 ms from each to the next, with 30 % of deviation, never over a fifth of the note; from the bass up three times in four | ours |
| No two stops alike | by our own measure the pace a finger stops a string at changes by 1.1 to 1.3 times from one time to the next, and the quicker, the less it rubs | from 1.6 times slower to 1.6 times faster, with 8 dB more or less rub; a note under half a second tends to the dry end, a longer one to the soft one | the spread measured, the rest ours |
| Fretless bass | | off its pitch by 3 cents, as a bow | ours |

## 7. Keyboards

| What | Found | Played | How sure |
|---|---|---|---|
| Fingers of a chord | | 1.5 ms | ours |
| The two hands | 4.4 ms on average over 63 344 pairs of notes of one pianist [24] | 3 ms | measured |
| The melody comes out, and first | struck harder, its key gets to the string sooner: it leads by 20 to 30 ms at the strings and by nothing at the keys [25] | the top note 3 more and the inner ones 3 less; 1.2 ms earlier for each step, 10 at most. Only on a piano | measured |
| A key comes up before it goes down again | 35 ms, a tuned rule [26] | 35 ms; 30 on an organ | taught |
| The pedal goes down before the last chord is let go | | such a chord does not ring on into the new one | taught |
| No force on an organ or a harpsichord | it is the instrument | none; a harpsichord rolls its chords by 5 ms a note | taught |

## 8. Bows, breath and the rest

| What | Found | Played | How sure |
|---|---|---|---|
| A breath of silence between tongued notes | the tongue touches the reed for 37 ms, whatever the tempo [27] | 30 ms; 8 for the turn of a bow; none in a slur | measured, ours |
| Players of a section are not together | 24 to 28 ms between the parts of quartets, which is too much for a band [28] | 5 ms in a chord | measured |
| The pitch is never quite on the key | tuning errors of a few cents, from no source that could be checked | 3 cents, never over 6, and none in a chord | ours |
| A harp rolls its chords | no measurement | 8 ms from a string to the next, 40 at most | ours |
| Mallets do not land together | | 3 ms | ours |
| A synthesizer | | leans on the metre by half and strays by 2 steps; 1.5 ms in a chord, 10 ms between notes on a key | ours |

## 9. Vibrato, by hand

Written evenly it is a wave of one rate and one depth, which is what a machine
does. By hand:

- **It waits** a fifth of the note, between a tenth and a third of a second (singers
  were measured at a fifth [29]), or until the bend is up, and opens over half a second.
- **A string pushed across the neck only goes up**: 30 cents from bottom to top when
  slight and 80 when wide. On a string that is already bent it goes down from the
  bend, because the hand can only let go, and never under its fret. A nylon string is rolled along the neck,
  15 or 40 cents either side, except on the first three frets, where it does not
  give [22]. Bowed, blown and sung notes go both ways, as written.
- **Each note has its own** rate (5 cycles a second on a neck and 5.5 elsewhere, 4 %
  of deviation) and depth (15 %).
- **Each cycle differs from the last**, not by much from its neighbour: 4.5 % in how
  long it lasts, 9 % in how far it goes.

## 10. Articulations a player chooses

Asked apart, because it changes which sound is heard and not only how.

**Played.**

- **Hi-hat.** The shoulder of the stick on the edge on the beat, and the tip on the
  top between: taught everywhere as the way to play eighths, with its opposite as a
  variant [30] [31]. All tip when the measure is soft (under velocity 65) or quick
  enough for two hands (under 0.13 s between most of its strokes); otherwise the edge
  for all of it when it is loud (from 105). An accent takes the edge in any measure. The
  whole measure decides, so that two hats at 64 and 66 do not jump.
- **Snare.** Rimshots for a loud backbeat (from 112, on a beat of a measure where a
  hi-hat or a ride keeps time) and away from the middle for a ghost or a very soft
  stroke (under 50) [32].
- **Guitar.** A slight vibrato on the last of the longest notes of a measure, when it
  lasts 0.7 s or more, it is not an open string and has nothing written on it, and its
  measure has no other note while it lasts and none that is let ring.

A kit without a recording of the edge, the rim or the side plays the stroke as it
always did.

**Measured on one sampled kit**, to know what the alternation does: the edge has the
same peak as the tip (from -1.0 to +0.4 dB) and 1.4 to 3.0 dB more energy, and is a
little brighter. The bow of a crash is 9 to 17 dB under its edge, so those are never
exchanged.

## 11. Left out, and why

- **A late snare, a pushed bass, a swing of its own.** Styles, not nature. Listeners
  liked them no better than none [33], and the triplet feel is written.
- **Phrases that speed up and slow down.** Right for one pianist alone; in a band the
  parts would come apart. A ritardando is written.
- **Bass notes before the chord, strings that start early because they speak slowly.**
  Over what a listener notices.
- **Breaths, scoops, blue thirds, leading tones raised.** Heard as notes, not as
  nature. To be written.
- **Vibrato on strings, voices and winds with none written.** Their samples usually
  have it, and two at once beat against each other.
- **Ghost notes, barks and cross-sticks nobody wrote; strings an upstroke would
  miss.** They change the music.
- **Crash on the bow, let ring and pedal by themselves, the motor of a vibraphone, a
  Leslie.** Too large, or a choice of the arranger.
- **Squeaks, pick noise, amplifier noise.** No figure for how often or how loud, and
  best left to the samples.
- **The sharp start of a hard plucked string.** Under what is heard.
- **A knob for how much.** One more thing to choose before anyone has asked for less or
  more.

## 12. What would settle the rest

- **The ear**, first: each switch on and off on the same song.
- Drums: the Groove MIDI Dataset (CC BY 4.0) labels the edge and the bow of each
  hi-hat stroke, so where drummers strike it can be counted by beat, not argued.
- Guitar: GuitarSet has a pickup for each string, enough for the force of up and down
  strokes and for real vibrato.
- Piano: MAESTRO and the Vienna 4x22 corpus, for how chords and hands spread.

None of them was downloaded. The figures of the code are constants with a name, so a
better one is one line.

## 13. Sources

1. Räsänen, Pulkkinen, Virtanen, Zollner and Hennig, "Fluctuations of hi-hat timing and
   dynamics in a virtuoso drum track of a popular music recording", PLoS ONE, 2015.
   <https://journals.plos.org/plosone/article?id=10.1371/journal.pone.0127902>
2. Hennig et al., "The nature and perception of fluctuations in human musical rhythms",
   PLoS ONE, 2011.
   <https://journals.plos.org/plosone/article?id=10.1371/journal.pone.0026457>
3. Senn, Kilchenmann, von Georgi and Bullerjahn, "The effect of expert performance
   microtiming on listeners' experience of groove", Frontiers in Psychology, 2016.
   <https://www.frontiersin.org/journals/psychology/articles/10.3389/fpsyg.2016.01487/pdf>
4. A count over 231 performances of the Groove MIDI Dataset, by others.
   <https://github.com/yggi/cells/pull/59>; the set:
   <https://magenta.withgoogle.com/datasets/groove>
5. Friberg and Sundberg, "Time discrimination in a monotonic, isochronous sequence", JASA,
   1995, as later papers cite it.
6. Câmara et al., "Just noticeable difference thresholds of asynchrony and non-isochrony in
   a multi-instrumental groove", 2026 (abstract). <https://doi.org/10.1121/10.0043887>
7. A study of synchronisation in ensembles, 2014.
   <https://www.ebi.ac.uk/europepmc/webservices/rest/PMC4196478/fullTextXML>
8. On the smallest difference heard between two piano tones, Psychology of Music, 2022
   (abstract). <https://journals.sagepub.com/doi/10.1177/03057356221126203>
9. Järveläinen, "Perception-based control of vibrato parameters in string instrument
   synthesis" (abstract).
   <https://www.researchgate.net/publication/228542049_Perception-based_control_of_vibrato_parameters_in_string_instrument_synthesis>
10. Tominaga et al., "Kinematic origins of motor inconsistency in expert pianists", 2016.
    <https://www.ebi.ac.uk/europepmc/webservices/rest/PMC4990412/fullTextXML>
11. Hofmann, Wesolowski and Goebl, "The tight-interlocked rhythm section", 2017.
    <https://pmc.ncbi.nlm.nih.gov/articles/PMC5706983>
12. Danielsen, Waadeland, Sundt and Witek, "Effects of instructed timing and tempo on snare
    drum sound in drum kit performance", 2015.
    <https://pure-oai.bham.ac.uk/ws/files/44723836/Danielsen_et_al_2015.pdf>
13. Timmers and Desain, "Vibrato: questions and answers from musicians and science", 2000.
    <https://www.mcg.uva.nl/mmm-2003/papers/mmm-35/mmm-35.pdf>
14. On the dynamics of melodies, Frontiers in Psychology, 2023.
    <https://www.frontiersin.org/articles/10.3389/fpsyg.2023.1269715>
15. Whack Studio, "How to humanize drum MIDI".
    <https://whackstudio.com/how-to-humanize-drum-midi/>
16. Toontrack's forum, on humanized double kicks. <https://www.toontrack.com/?p=1898575>
17. Polak, "Rhythmic feel as meter", Music Theory Online 16.4, 2010.
    <https://www.mtosmt.org/issues/mto.10.16.4/mto.10.16.4.polak.html>
18. Carter and von Appen, "Measuring the myth: microtiming and tempo variability in the music
    of the Rolling Stones". <https://tnp.mtsnys.org/vol49-50/carter_von_appen>
19. Freire, Armondes, Viana and Silva, "Strumming on an acoustic nylon guitar", SMC, 2018.
    <https://zenodo.org/records/1422685/files/smc_2018_077.pdf>
20. Freire, Nézio and dos Reis, "Analysis of the simultaneity, voice/layer balance and
    rhythmic phrasing in works for guitar", SMC, 2014.
    <https://zenodo.org/record/850753/files/smc_2014_156.pdf>
21. Grimes, "String theory: the physics of string-bending and other electric guitar
    techniques", PLoS ONE, 2014.
    <https://journals.plos.org/plosone/article?id=10.1371/journal.pone.0102088>
22. Rodrigues, "O vibrato no violão", master's dissertation, UFMG, 2014.
    <https://repositorio.ufmg.br//bitstreams/dae7dfe1-d51f-47d0-b4f0-36ca5f79b096/download>
23. Nézio, master's dissertation on the right hand of the guitar, UFMG, 2012.
    <https://repositorio.ufmg.br/bitstream/1843/AAGS-95LJVL/1/lucas_n_zio_malta___disserta__o.pdf>
24. Goebl, Flossmann and Widmer, "Investigations of between-hand synchronization in Magaloff's
    Chopin", Computer Music Journal, 2010.
    <https://continuum-hypothesis.com/music/Goebl-InvestigationsBetweenHandSynchronization-2010.pdf>
25. Goebl, "Melody lead in piano performance: expressive device or artifact?", JASA, 2001.
    <https://iwk.mdw.ac.at/goebl/papers/Goebl_JASA2001_melodyLead.pdf>
26. Friberg, Bresin and Sundberg, "Overview of the KTH rule system for musical performance",
    2006. <https://continuum-hypothesis.com/music/kth.pdf>
27. Pàmies-Vilà, Hofmann and Chatziioannou, "Analysis of tonguing and blowing actions during
    clarinet performance", Frontiers in Psychology, 2018.
    <https://www.frontiersin.org/journals/psychology/articles/10.3389/fpsyg.2018.00617/full>
28. Wing, Endo, Bradbury and Vorberg, "Optimal feedback correction in string quartet
    synchronization", 2014. <https://pmc.ncbi.nlm.nih.gov/articles/PMC3928944>
29. "Lieder singers delay vibrato onset: some acoustic evidence", ISMA, 2010.
    <https://www.acoustics.asn.au/conference_proceedings/ICA2010/cdrom-ISMA2010/papers/p58.pdf>
30. DrumMate, "Hi-hat techniques explained".
    <https://www.drummate.net/en/blog/hi-hat-techniques-explained/>; Bonedo, "Drum-Programming
    Tutorial 4: HiHats", <https://www.bonedo.de/artikel/drum-programming-tutorial-4/>
31. Drum! Magazine, "The art of cymbal striking" and "How to get that tasty 16th-note hi-hat
    feel". <https://drummagazine.com/the-art-of-cymbal-striking/>,
    <https://drummagazine.com/lesson-how-to-get-that-tasty-16th-note-hi-hat-feel/>
32. DrumMate, "How to hit a snare drum".
    <https://www.drummate.net/en/blog/snare-drum-sounds-how-to-hit/>
33. Frühauf, Kopiez and Platz, "Music on the timing grid", Musicae Scientiae, 2013 (abstract).
    <https://sage.cnpereading.com/doi/10.1177/1029864913486793>
