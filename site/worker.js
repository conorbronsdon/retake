// Serves the Retake page, the files in docs/, at nodetool.ai/retake/.
export default {
  async fetch(request, env) {
    const url = new URL(request.url);
    // The page uses relative addresses, so it needs the last slash.
    if (url.pathname === "/retake") {
      url.pathname = "/retake/";
      return Response.redirect(url.toString(), 301);
    }
    // The route is a prefix. Other names that start with "retake" belong to the main site.
    if (!url.pathname.startsWith("/retake/")) return fetch(request);
    url.pathname = url.pathname.slice("/retake".length);
    if (url.pathname === "/") url.pathname = "/index.html";
    return env.ASSETS.fetch(new Request(url, request));
  },
};
