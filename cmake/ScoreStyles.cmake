# Additional music and chord fonts (ADR-0455). The CLI reads them from
# bin/fonts and the desktop app maps the same files from its resources.
set(_styles_url "https://raw.githubusercontent.com/musescore/MuseScore/v4.5.2/fonts")
set(_styles_cache "${GHOSTNOTE_DOWNLOAD_CACHE}/score-styles-4.5.2")
set(GHOSTNOTE_SCORE_FONTS "")
foreach(_asset IN ITEMS
    "leland/Leland.otf|Leland.otf|f1aca0fe5226a4ef13df386dbce380be9f92f91ac4722556bb159d66893300b5"
    "leland/leland_metadata.json|Leland.json|5da2c3cecd7d2d5855058cf26515cd43bfc6d6253209ee2c34a05b6f812002c2"
    "leland/LICENSE.txt|Leland-OFL.txt|5267f6c8e8bac5b78ac024be1bc6e325eb3621485647902fb684cc41e22ffc11"
    "finalemaestro/FinaleMaestro.json|FinaleMaestro.json|6764d2e4913c9bdda22a3f3eebed042c87ffd3ac003532ab3692d44caff634da"
    "finalemaestro/FinaleMaestro.otf|FinaleMaestro.otf|cdc6db8f7549df8b78014c2657f228b3f0e90666c1b8282f205a1ee907c7d60b"
    "finalemaestro/OFL.txt|FinaleMaestro-OFL.txt|974884e1f783869a2dd845cb6c44d9ca2d177edd2038ffab9f91e464d4f9286a"
    "petaluma/OFL.txt|Petaluma-OFL.txt|5789e74d38031e93a4fbdb0a72392d1fd58cf15c29da3efa695c5099433ad0ce"
    "petaluma/Petaluma.otf|Petaluma.otf|33e43610a2a753985b19a9e7bd83dd93aa789f749db7dbed84d3b7f75348d993"
    "petaluma/petaluma_metadata.json|Petaluma.json|5f8e67c8b6e2a9d6f16f933307903149957a9335b8b1577f056daa9564f7bed1"
    "petaluma/PetalumaScript.otf|PetalumaScript.otf|3b4be972cc9f857a7c1019ff49cd07cb083d5cc99058c0fb8563897fc75c32c8"
    "musejazz/metadata.json|MuseJazz.json|3f454043fe27aea921934aa80122c4db24737237dbad0ce72bc6a78d12a32832"
    "musejazz/MuseJazz.otf|MuseJazz.otf|3f5749fa182edba8333e8e0b85995370dfe6b3648a559b66613a9976c6d2b267"
    "musejazz/MuseJazzText.otf|MuseJazzText.otf|681d1f09f2d217006bcd1842f6aeb46f8850b073ec01348bd2218cf5c5c988af"
    "musejazz/OFL.txt|MuseJazz-OFL.txt|a1d08d23b056ac86ecd169ac60a069ec760c0be6d5ce980a3a2c5e38e68f4c42"
    "finalebroadway/FinaleBroadway.json|FinaleBroadway.json|fe8dda177feb95916e108790b5e16fc6ba17dc06b2cfa8436664b334ee324cf6"
    "finalebroadway/FinaleBroadway.otf|FinaleBroadway.otf|f8c325518258fa621ac9de80d9068b702c876687b807da94889bc0aa85b282e0"
    "finalebroadway/FinaleBroadwayText.otf|FinaleBroadwayText.otf|9d861522cf6832349b81b5a6663d6e9788d33503791e3cce772a8f76c63372db"
    "finalebroadway/OFL.txt|FinaleBroadway-OFL.txt|974884e1f783869a2dd845cb6c44d9ca2d177edd2038ffab9f91e464d4f9286a")
  string(REPLACE "|" ";" _fields "${_asset}")
  list(GET _fields 0 _source)
  list(GET _fields 1 _target)
  list(GET _fields 2 _sha)
  set(_cached "${_styles_cache}/${_target}")
  ghostnote_fetch_file("${_styles_url}/${_source}" "${_cached}" "${_sha}" "Score styles: ${_target}")
  file(COPY "${_cached}" DESTINATION "${GHOSTNOTE_FONT_DIR}")
  if(NOT _target MATCHES "[.]txt$")
    list(APPEND GHOSTNOTE_SCORE_FONTS "${GHOSTNOTE_FONT_DIR}/${_target}")
  endif()
endforeach()
