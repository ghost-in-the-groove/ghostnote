# SPDX-License-Identifier: AGPL-3.0-or-later
# The relay test times 100 round trips between two processes. Scheduling
# several window smoke tests beside it also measures their CPU contention.
set_tests_properties("app.chat: the real relay keeps a connection for repeated calls and stops with it"
  PROPERTIES RUN_SERIAL TRUE)
