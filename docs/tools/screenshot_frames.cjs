// Screenshot every HTML frame written by ansi_to_html.py.
//
// Usage: node docs/tools/screenshot_frames.cjs frames/
//        (needs the puppeteer package; NODE_PATH can point at it)
//
// Then join the frames, one per second:
//   ffmpeg -framerate 1 -i frames/f%03d.png \
//     -vf "scale=760:-1:flags=lanczos,split[a][b];[a]palettegen=max_colors=96[p];[b][p]paletteuse=dither=none" \
//     -loop 0 docs/screenshots/simulation.gif
const puppeteer = require('puppeteer');
const fs = require('fs'), path = require('path');
(async () => {
  const dir = process.argv[2];
  const browser = await puppeteer.launch({args:['--no-sandbox']});
  const page = await browser.newPage();
  await page.setViewport({width: 760, height: 420, deviceScaleFactor: 2});
  const files = fs.readdirSync(dir).filter(f => f.endsWith('.html')).sort();
  for (const f of files) {
    await page.goto('file://' + path.join(dir, f));
    await page.evaluateHandle('document.fonts.ready');
    const el = await page.$('.win');
    await el.screenshot({path: path.join(dir, f.replace('.html', '.png'))});
  }
  await browser.close();
})();
