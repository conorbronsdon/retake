// Serves the Retake page at nodetool.ai/retake/ from GitHub Pages.
const FROM = "https://nodetool-ai.github.io";
const PASS = ["accept", "if-none-match", "if-modified-since", "if-range", "range"];

export default {
  async fetch(request) {
    const url = new URL(request.url);
    // The page uses relative addresses, so it needs the last slash.
    if (url.pathname === "/retake") {
      url.pathname = "/retake/";
      return Response.redirect(url.toString(), 301);
    }
    // The route is a prefix. Other names that start with "retake" belong to the main site.
    if (!url.pathname.startsWith("/retake/")) return fetch(request);
    if (request.method !== "GET" && request.method !== "HEAD") {
      return new Response("Method not allowed\n", { status: 405, headers: { allow: "GET, HEAD" } });
    }
    // Only these headers go to GitHub: no cookies of nodetool.ai.
    const headers = new Headers();
    for (const name of PASS) {
      const value = request.headers.get(name);
      if (value) headers.set(name, value);
    }
    return fetch(FROM + url.pathname, { method: request.method, headers });
  },
};
