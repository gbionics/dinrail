# Web application of dr_multipleimages_web_viewer

These files are embedded in the device at build time (see `EmbedWebAssets.cmake`), so the page works
without internet access and there is nothing to install.

| File | Description |
|:-----|:------------|
| `index.html`, `style.css`, `app.js` | The web page, written for this device. |
| `livekit-client.umd.js` | The LiveKit JavaScript client, vendored without modifications. |
| `LICENSE-livekit-client` | Apache-2.0 license of the LiveKit JavaScript client. |

## Updating livekit-client.umd.js

The file is the browser (UMD) bundle of the [`livekit-client`](https://www.npmjs.com/package/livekit-client)
npm package, from its `dist/` folder. It is currently version **2.26.3**.

1. Choose the version, for example the latest one with `npm view livekit-client version`.
2. Download the bundle of that version, without changing it:

   ```
   curl -L -o livekit-client.umd.js https://cdn.jsdelivr.net/npm/livekit-client@<version>/dist/livekit-client.umd.js
   ```

   (or `npm pack livekit-client@<version>` and take `package/dist/livekit-client.umd.js`).
3. Replace the file in this folder, and update the license in `LICENSE-livekit-client` if it changed
   (<https://github.com/livekit/client-sdk-js/blob/main/LICENSE>).
4. Update the version in this README.
5. Check that `app.js` still works with the new version. It uses `Room`, `RoomEvent` (`TrackPublished`,
   `TrackSubscribed`, `TrackUnsubscribed`, `Reconnecting`, `Reconnected`, `Disconnected`), `Track.Kind`,
   `room.connect(url, token, { autoSubscribe: false })`, `localParticipant.performRpc()`,
   `remoteParticipants`, `trackPublications` and `publication.setSubscribed()`. The release notes of
   the client list the breaking changes.
6. Rebuild, run `harness_device_DinRailMultipleImagesWebViewer`, which checks that the library is
   served, and try the page with a LiveKit server, for example with
   `src/yarp-tools/dinrail-runner/examples/webViewer_fake_camera.xml`.

The LiveKit server and the clients of different versions are normally compatible, but the server of
the example should not be much older than the client library.
