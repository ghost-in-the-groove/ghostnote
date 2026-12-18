# Chat and score tools

`ghostnote_chat` runs the eight score tools and handles protocol messages
without a GUI, a network connection or a worker thread. The application and
the command line supply a `Host`. See [ADR-0452](../../docs/adr/0452-the-chat-its-tools-its-wire-and-its-panel.md)
for the message formats and [the command reference](../cli/README.md) for
the editing language and replay commands.

- `context`, `read` and `find` return compact text by default. Ask for
  `json` on a read or a search to get structured data. Use the returned
  cursor as `from` for the next page. A normal page holds 4 KiB.
- `edit` checks the whole list of steps for file access before it runs
  anything. The steps run against a temporary document. On success the
  host receives one command group. Undo in a step only sees that temporary
  document. The window joins groups from the same turn while they remain
  adjacent in the player's history.
- `play`, `view`, `render` and `file` depend on the host. A file opened
  with `ghostnote-cli mcp --in song.ghost` stays in memory. Add
  `--out copy.ghost` to allow a save to that path.

The MCP server accepts one JSON-RPC message per line. A host may defer a
call while the player decides. Cancellation and disconnection withdraw
the request. The application keeps external programs on a separate local
connection, disabled by default. A permission for one conversation does
not apply to that connection.

The ACP client and the chat completions loop both consume recorded replies
in [the tests](../../tests/chat). The loop can issue at most 16 calls per
turn. Context attached to a message is separate from permission to call a
tool. The player can preview the attachment and require approval for reads.
