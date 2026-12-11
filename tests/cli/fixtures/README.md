# Fixtures of the CLI cases

Files the cases of `tests/cli/cases/` read. Each is made for the tests, by
the project, and released under CC0 like the test corpus (`tests/corpus/`).

- `two-size.nam`: a capture file in the layout of a trainer's two-size file
  (a container of two small WaveNets, up to size 0.5 and up to 1.0), with
  pseudo-random weights from a fixed generator. It is not a model of any amp:
  it exists to be played, timed and listed.
- `not-a-capture.nam`: text a capture reader must refuse.
