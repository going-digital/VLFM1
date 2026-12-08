# VL physical model editor

This standalone model panel uses `js/model.js` from [urtzurd’s PLG150-VL Web Editor](https://github.com/urtzurd/plg150-vl-web-editor/tree/507b63a7a05e54a688cbe678715514df28f8e6f3). The file is included unmodified. The editor files in this directory are available under [GPL-3.0](LICENSE).

The panel runs in a sandboxed frame. It receives a native 1,550-byte voice through a dedicated browser message port and returns the revised 1,387-byte Element when the user selects **Apply model edits**. VLFM1 handles MIDI connections, Common parameters, file operations and firmware builds outside the panel.

The distributed files include the model parameter definitions and editor code. Users supply voice data locally.
