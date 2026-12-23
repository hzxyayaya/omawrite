const {mathjax} = require('mathjax-full/js/mathjax.js')
const {TeX} = require('mathjax-full/js/input/tex.js')
const {SVG} = require('mathjax-full/js/output/svg.js')
const {liteAdaptor} = require('mathjax-full/js/adaptors/liteAdaptor.js')
const {RegisterHTMLHandler} = require('mathjax-full/js/handlers/html.js')
require('mathjax-full/js/input/tex/ams/AmsConfiguration.js')
require('mathjax-full/js/input/tex/boldsymbol/BoldsymbolConfiguration.js')
require('mathjax-full/js/input/tex/textmacros/TextMacrosConfiguration.js')
const adaptor = liteAdaptor()
RegisterHTMLHandler(adaptor)
const tex = new TeX({
   packages:['base','ams','boldsymbol','textmacros'],
   maxMacros:500, maxBuffer:8192,
   formatError: (_jax,err)=>{throw new Error(err.message)}
})
const doc = mathjax.document('', {InputJax:tex, OutputJax:new SVG({fontCache:'none'})})
export function typeset(src, display){
  tex.reset()
  const svg = adaptor.firstChild(doc.convert(src,{display,em:16,ex:8,containerWidth:80*16}))
  // QtSvg implements SVG Tiny, which omits nested viewports. MathJax
  // places the straight extenders of tall braces, brackets and long arrows
  // in cropped sub-SVGs at 1.5x length. Fit the extender to that viewport
  // with a group transform instead, keeping the same center point.
  for (const ext of adaptor.tags(svg, 'svg').slice(1)) {
    const attr = key => adaptor.getAttribute(ext, key)
    const [x, y, width, height] = attr('viewBox').split(' ').map(Number)
    const glyph = adaptor.lastChild(ext)
    if (!glyph) continue
    const transform = adaptor.getAttribute(glyph, 'transform') || ''
    const vertical = transform.startsWith('scale(1,')
    const sx = vertical ? 1 : 2/3
    const sy = vertical ? 2/3 : 1
    const tx = Number(attr('x')) + width/2 - sx*(x+width/2)
    const ty = Number(attr('y')) + height/2 - sy*(y+height/2)
    const group = adaptor.node('g', {
      transform: 'translate(' + tx + ',' + ty + ') scale(' + sx + ',' + sy + ')'
    })
    adaptor.append(group, glyph)
    adaptor.replace(group, ext)
  }
  return adaptor.outerHTML(svg)
}
