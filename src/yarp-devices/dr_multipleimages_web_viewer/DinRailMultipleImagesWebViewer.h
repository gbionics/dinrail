// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#ifndef DINRAIL_MULTIPLEIMAGES_WEB_VIEWER_H
#define DINRAIL_MULTIPLEIMAGES_WEB_VIEWER_H

#include "DinRailMultipleImagesNWSLiveKit.h"
#include "LiveKitTransport.h"

#include <yarp/dev/DeviceDriver.h>
#include <yarp/dev/WrapperSingle.h>

#include <chrono>
#include <functional>
#include <memory>

// clang-format off
/**
 * @brief `dr_multipleimages_web_viewer`: shows the images of a dinrail::IMultipleImages device in a
 * web browser.
 *
 * The device can be attached to any device that implements dinrail::IMultipleImages: a physical
 * camera, a fake one, or `dr_multipleimages_nwc_livekit` to show the images of a remote robot.
 * It has two parts:
 * - a small web server, that provides the web page (embedded in the device, there is nothing to
 *   install), the address of the LiveKit server and a short-lived receive-only token for each
 *   browser, and the description of the images;
 * - the streaming of the images to the browsers through LiveKit (WebRTC), that is the same of
 *   `dr_multipleimages_nws_livekit`: each browser asks the images, size and rate that it wants
 *   with its RPC, and the images are only read, rendered and encoded while there are browsers.
 *   DEPTH16 images are shown with colors.
 *
 * A LiveKit server is needed, for example `livekit-server --dev` for a first try. Open
 * `http://<address of the robot>:<port>` in a browser to see the cameras. Some options can be set
 * in the URL, see the README: `?images=rgb,depth&fps=10&width=640`.
 *
 * | Parameter name       | Type   | Units   | Default Value                              | Required | Description                                                                                                |
 * |:--------------------:|:------:|:-------:|:------------------------------------------:|:--------:|:----------------------------------------------------------------------------------------------------------|
 * | port                 | int    | -       | 8080                                       | No       | Port of the web server, 0 to use a free one                                                                |
 * | bind_address         | string | -       | `127.0.0.1`                                | No       | Address of the web server: `0.0.0.0` makes it reachable from the network, without authentication          |
 * | url                  | string | -       | `LIVEKIT_URL` or `ws://127.0.0.1:7880`     | No       | URL of the LiveKit server that this device connects to                                                     |
 * | public_url           | string | -       | see below                                  | No       | URL of the LiveKit server for the browsers                                                                 |
 * | room_name            | string | -       | `dinrail`                                  | No       | Room of the LiveKit server                                                                                 |
 * | server_identity      | string | -       | `robot`                                    | No       | Identity of this device in the room                                                                        |
 * | api_key              | string | -       | `LIVEKIT_API_KEY`                          | Yes (*)  | API key of the LiveKit server, to create the tokens                                                        |
 * | api_secret           | string | -       | `LIVEKIT_API_SECRET`                       | Yes (*)  | API secret of the LiveKit server, to sign the tokens. It is never sent to the browsers                     |
 * | token_validity       | double | s       | 600                                        | No       | Time in which the token of a browser can be used to join the room                                          |
 * | fps                  | double | Hz      | 30                                         | No       | Maximum rate of the images, it limits the rate of the browsers                                             |
 * | fps_options          | list of doubles | Hz | `(1 5 10 15 30)`                        | No       | Positive values offered by the Rate control                                                               |
 * | default_fps          | double | Hz      | 10                                         | No       | Initial Rate selection, still limited by `fps`                                                            |
 * | width_options        | list of ints | px | `(0 1280 640 320)`                        | No       | Maximum widths offered by the Size control; `0` means native resolution                                   |
 * | default_width        | int    | px      | 640                                        | No       | Initial Size selection; `0` means native resolution                                                       |
 * | max_clients          | int    | -       | 8                                          | No       | Maximum number of browsers at the same time                                                                |
 * | max_total_pixel_rate | double | pixel/s | 0 (no limit)                               | No       | Maximum sum, over all the browsers and images, of `width * height * fps`                                   |
 * | depth_min            | double | mm      | 200                                        | No       | Nearest distance of the colors used for the depth images                                                   |
 * | depth_max            | double | mm      | 5000                                       | No       | Farthest distance of the colors used for the depth images                                                  |
 *
 * (*) If the parameters are missing and `url` is on this machine, the default credentials of
 * `livekit-server --dev` (`devkey` and `secret`) are used, with a warning.
 *
 * If `public_url` is not set, the LiveKit server is reached by the browsers at the same host that
 * they used to reach this device, with the scheme and port of `url`. So, if `url` is
 * `ws://127.0.0.1:7880` and the page is opened at `http://192.168.1.10:8080`, the browser connects
 * to `ws://192.168.1.10:7880`.
 *
 * There is no authentication: everyone who can reach the web server can see the images, and the
 * tokens that it provides can join the room (receive-only, but they can send RPC). Use it
 * only in trusted networks.
 */
// clang-format on
class DinRailMultipleImagesWebViewer : public yarp::dev::DeviceDriver,
                                       public yarp::dev::WrapperSingle
{
public:
    DinRailMultipleImagesWebViewer();
    DinRailMultipleImagesWebViewer(const DinRailMultipleImagesWebViewer&) = delete;
    DinRailMultipleImagesWebViewer(DinRailMultipleImagesWebViewer&&) = delete;
    DinRailMultipleImagesWebViewer& operator=(const DinRailMultipleImagesWebViewer&) = delete;
    DinRailMultipleImagesWebViewer& operator=(DinRailMultipleImagesWebViewer&&) = delete;
    ~DinRailMultipleImagesWebViewer() override;

    // yarp::dev::DeviceDriver
    bool open(yarp::os::Searchable& config) override;
    bool close() override;

    // yarp::dev::WrapperSingle
    bool attach(yarp::dev::PolyDriver* poly) override;
    bool detach() override;

    /**
     * @brief Port of the web server, that is useful if the parameter `port` is 0.
     * @return The port, or 0 if the device is not open.
     */
    int port() const;

    /**
     * @brief The streaming part of the device. Used to test the device without a LiveKit server.
     */
    DinRailMultipleImagesNWSLiveKit& streamer();

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

#endif // DINRAIL_MULTIPLEIMAGES_WEB_VIEWER_H
