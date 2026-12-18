# dinrail-camera

Interfaces that depend on OpenCV live in `dinrail::dinrail-camera`, which links OpenCV core.
`dinrail::dinrail` does not depend on OpenCV. Enable them with `-DDINRAIL_USES_OPENCV=ON`.
This directory can also be built independently against an installed dinrail.

Consumers use `find_package(dinrail-camera REQUIRED)` and link `dinrail::dinrail-camera`.

Images are owned `cv::Mat` values, see `dinrail::ImageFormat` in `IMultipleImages.h`:
BGR images use `CV_8UC3` (OpenCV channel order), BGRA images use `CV_8UC4`, and depth images
use `CV_16UC1` with distances in millimetres.

The `dr_camera_fake` device (in `src/camera-devices`) implements `IMultipleImages` and its
simulation interface for tests and simulations.
