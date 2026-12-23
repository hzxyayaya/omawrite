# Offline formula layout

The self-contained math.js file is a minified build of MathJax 3.2.2, copyright
the MathJax Consortium, under the Apache 2.0 license in LICENSE. The source
package is available at https://github.com/mathjax/MathJax-src/tree/3.2.2.
The local entry point selects a limited set of TeX packages and the SVG output
with embedded glyph paths. No network, browser, DOM, Node or external TeX
installation is needed at runtime. The native Qt application calls this
function with a string argument inside QJSEngine and renders SVG with QtSvg.

To regenerate only when updating the library, run `npm ci --ignore-scripts`
then `npm run build` in this directory. Commit the compiled output along with
the package lockfile and corresponding license.
