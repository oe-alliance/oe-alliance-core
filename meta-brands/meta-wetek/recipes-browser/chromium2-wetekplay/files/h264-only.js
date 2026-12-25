
/* First WeTek Play: the decoder of the box has H.264 up to 1080 lines, not VP9
 * or AV1, which are too much for its two Cortex-A9. */
(function () {
	"use strict";
	var others = /vp0?9|av01/i;
	if (window.MediaSource && MediaSource.isTypeSupported) {
		var typeSupported = MediaSource.isTypeSupported.bind(MediaSource);
		MediaSource.isTypeSupported = function (type) {
			return others.test(type) ? false : typeSupported(type);
		};
	}
	var capabilities = navigator.mediaCapabilities;
	if (capabilities && capabilities.decodingInfo) {
		var decodingInfo = capabilities.decodingInfo.bind(capabilities);
		try {
			Object.defineProperty(capabilities, "decodingInfo", {configurable: true, value: function (configuration) {
				var video = configuration && configuration.video;
				if (video && others.test(video.contentType)) {
					return Promise.resolve({supported: false, smooth: false, powerEfficient: false});
				}
				return decodingInfo(configuration);
			}});
		} catch (error) {
			console.log("[Chromium2] media capabilities " + error);
		}
	}
}());
