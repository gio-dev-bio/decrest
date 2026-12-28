// Renders the panel drawing (panel.html) into the images the plug-in embeds.
// Usage: node export.js   (needs playwright and a Chromium)
const { chromium } = require(process.env.PLAYWRIGHT || 'playwright');
const path = require('path'), out = path.join(__dirname, '..', 'assets');
(async () => {
  const b = await chromium.launch({ executablePath: process.env.CHROME });
  const p = await b.newPage({ viewport: { width: 1280, height: 900 }, deviceScaleFactor: 2, reducedMotion: 'reduce' });
  await p.goto('file://' + path.join(__dirname, 'panel.html'), { waitUntil: 'load' });
  await p.evaluate(() => document.fonts.ready);
  await p.addStyleTag({ content: 'html,body,main{background:none!important;display:block!important;margin:0!important;padding:0!important;height:auto!important;width:1280px!important}.scroll{padding:0!important;overflow:visible!important}p{display:none}.off,.off *{visibility:hidden!important}.solo{visibility:visible!important}.solo *{visibility:visible!important}' });
  await p.evaluate(() => {
    const q = s => [...document.querySelectorAll(s)];
    window.moving = [...q('#inn,#ins,#outn,#outs,#mark,#gr,#target,#ceiling,#punch,#osP,.bat,#autoL,#matchL,#lockL,.cap,#on,#trace,#limit,#limT,#ciD,#coD,#crD,#grD,#cpuD')];
    q('.rot,#osP').forEach(e => e.removeAttribute('transform'));
    q('#on .focus,#target .focus').forEach(e => e.remove());
  });
  const shot = (name, x, y, w, h, opt = {}) => p.screenshot({ path: path.join(out, name), clip: { x, y, width: w, height: h }, omitBackground: true, ...opt });
  await p.evaluate(() => { document.documentElement.style.setProperty('background', '#16110d', 'important'); window.moving.forEach(e => e.classList.add('off')) });
  await shot('panel.jpg', 0, 0, 1280, 876, { type: 'jpeg', quality: 92, omitBackground: false });
  await p.evaluate(() => { document.documentElement.style.setProperty('background', 'transparent', 'important'); document.querySelector('#unit').classList.add('off') });
  const solo = async (name, pick, x, y, w, h) => {
    await p.evaluate(s => { document.querySelectorAll('.solo').forEach(e => e.classList.remove('solo'));
      window.moving.forEach(e => e.classList.remove('off')); eval(s).forEach(e => e.classList.add('solo')) }, pick);
    await shot(name, x, y, w, h);
  };
  const all = s => `[...document.querySelectorAll('${s}')]`;
  await solo('knob_body.png', `[document.querySelectorAll('#target .rot')[0]]`, 548, 120, 184, 184);
  await solo('knob_top.png', `[...document.querySelector('#target').children].filter(e=>!e.classList.contains('rot'))`, 548, 120, 184, 184);
  await solo('knob_mark.png', `[document.querySelectorAll('#target .rot')[1]]`, 548, 120, 184, 184);
  await solo('selector.png', all('#osP'), 927, 706, 80, 80);
  await solo('toggle.png', all('#auto .bat'), 558, 706, 60, 100);
  await solo('lamp.png', all('#autoL'), 564, 662, 48, 48);
  await solo('mode_clean.png', all('#punch'), 92, 24, 176, 40);
  await solo('button.png', all('#learn .cap'), 811, 731, 50, 50);
  await solo('power_in.png', all('#on'), 1052, 700, 120, 76);
  await p.evaluate(() => document.querySelector('#on').onclick());
  await solo('power_bypass.png', all('#on'), 1052, 700, 120, 76);
  await p.evaluate(() => document.querySelector('#punchy').onclick());
  await solo('mode_punch.png', all('#punch'), 92, 24, 176, 40);
  await b.close();
})();
