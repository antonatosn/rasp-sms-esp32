#pragma once
#include <pgmspace.h>

// On-Device Web UI console (monochrome zinc infrastructure console matching RaspSMS manager)
static const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<meta name="theme-color" content="#09090b">
<link rel="icon" type="image/svg+xml" href="data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24' fill='none' stroke='%23fafafa' stroke-width='1.85' stroke-linecap='round' stroke-linejoin='round'%3E%3Crect x='0.6' y='0.6' width='22.8' height='22.8' rx='5.5' fill='%2309090b' stroke='%2327272a' stroke-width='1.1'/%3E%3Cpath d='M5.5 5.25H18.5C19.33 5.25 20 5.92 20 6.75V15.75C20 16.58 19.33 17.25 18.5 17.25H10.2L6.25 20.1V17.25H5.5C4.67 17.25 4 16.58 4 15.75V6.75C4 5.92 4.67 5.25 5.5 5.25Z'/%3E%3Cpath d='M7.75 9.25L10.35 11.4L7.75 13.55M12.1 13.5H15.9'/%3E%3Ccircle cx='16.4' cy='8.9' r='1.55' fill='%2310b981' stroke='none'/%3E%3C/svg%3E">
<title>T-Call Relay</title>
<script>
(function(){try{var s=localStorage.getItem('raspsms_theme');var t=(s==='light'||s==='dark')?s:(window.matchMedia&&window.matchMedia('(prefers-color-scheme: light)').matches?'light':'dark');document.documentElement.setAttribute('data-theme',t);}catch(e){document.documentElement.setAttribute('data-theme','dark');}})();
</script>
<style>
:root,[data-theme='dark']{
  color-scheme:dark;
  --bg:#09090b;--bg-raised:#0e0e11;--bg-subtle:#0b0b0d;--bg-hover:#18181b;
  --bg-selected:#1f1f23;--bg-input:#0b0b0d;--bg-inset:#0b0b0d;--backdrop:rgba(0,0,0,.6);
  --border:#232327;--border-subtle:#1a1a1d;--border-strong:#2f2f34;--border-hover:#3f3f46;
  --fg:#e4e4e7;--fg-strong:#fafafa;--fg-muted:#a1a1aa;--fg-subtle:#71717a;--fg-faint:#52525b;
  --primary-bg:#fafafa;--primary-fg:#09090b;--primary-hover:#d4d4d8;
  --ok:#10b981;--ok-fg:#34d399;--info:#a1a1aa;--info-fg:#d4d4d8;
  --warn:#f59e0b;--warn-fg:#fbbf24;--warn-border:rgba(245,158,11,.32);
  --err:#ef4444;--err-fg:#f87171;--err-bg:rgba(239,68,68,.08);--err-border:rgba(239,68,68,.32);
  --off:#52525b;
}
[data-theme='light']{
  color-scheme:light;
  --bg:#ffffff;--bg-raised:#ffffff;--bg-subtle:#fafafa;--bg-hover:#f4f4f5;
  --bg-selected:#ececee;--bg-input:#ffffff;--bg-inset:#fafafa;--backdrop:rgba(9,9,11,.32);
  --border:#e4e4e7;--border-subtle:#f0f0f2;--border-strong:#d4d4d8;--border-hover:#a1a1aa;
  --fg:#27272a;--fg-strong:#09090b;--fg-muted:#52525b;--fg-subtle:#71717a;--fg-faint:#a1a1aa;
  --primary-bg:#18181b;--primary-fg:#fafafa;--primary-hover:#3f3f46;
  --ok:#10b981;--ok-fg:#047857;--info:#71717a;--info-fg:#3f3f46;
  --warn:#f59e0b;--warn-fg:#b45309;--warn-border:rgba(217,119,6,.35);
  --err:#ef4444;--err-fg:#b91c1c;--err-bg:rgba(239,68,68,.06);--err-border:rgba(220,38,38,.3);
  --off:#a1a1aa;
}
:root{
  --font-sans:'Inter','Geist',ui-sans-serif,system-ui,-apple-system,BlinkMacSystemFont,'Segoe UI',Roboto,Helvetica,Arial,sans-serif;
  --font-mono:'JetBrains Mono','Geist Mono',ui-monospace,SFMono-Regular,'SF Mono',Menlo,Consolas,'Liberation Mono',monospace;
  --radius:6px;--radius-sm:4px;--head-h:44px;--sidebar-w:224px;--drawer-w:420px;
}
*,*::before,*::after{box-sizing:border-box}
*{scrollbar-width:thin;scrollbar-color:var(--border-strong) transparent}
html,body{margin:0;padding:0;height:100%;background:var(--bg);color:var(--fg);font-family:var(--font-sans);font-size:13px;line-height:1.45;-webkit-font-smoothing:antialiased;-moz-osx-font-smoothing:grayscale}
button,input,textarea,select{font:inherit;color:inherit}
h1,h2,h3,p{margin:0}
code,kbd,pre,.mono{font-family:var(--font-mono);font-variant-numeric:tabular-nums;font-feature-settings:'tnum' 1,'calt' 0;letter-spacing:0}
code,.mono{font-size:.94em}
:focus-visible{outline:1px solid var(--fg-muted);outline-offset:1px}
input[type='checkbox']{width:14px;height:14px;margin:0;accent-color:var(--fg-strong);cursor:pointer;flex:none}
.sprite{display:none}
.ic{display:inline-block;flex:none;fill:none;stroke:currentColor;stroke-width:1.75;stroke-linecap:round;stroke-linejoin:round;vertical-align:middle}
[hidden]{display:none!important}

/* Utilities */
.row{display:flex;align-items:center;gap:8px;min-width:0}
.row.wrap{flex-wrap:wrap}.row.between{justify-content:space-between}.row.end{justify-content:flex-end}
.stack{display:flex;flex-direction:column;gap:8px;min-width:0}
.gap-4{gap:4px}.gap-6{gap:6px}.gap-12{gap:12px}.gap-16{gap:16px}
.spacer{flex:1}.grow{flex:1;min-width:0}.none{flex:none}
.constrain{max-width:1080px}
.muted{color:var(--fg-muted)}.subtle{color:var(--fg-subtle)}.faint{color:var(--fg-faint)}
.strong{color:var(--fg-strong);font-weight:600}.medium{font-weight:500}
.xs{font-size:11px}.sm{font-size:12px}.right{text-align:right}.nowrap{white-space:nowrap}
.break{overflow-wrap:anywhere;word-break:break-word}
.truncate{overflow:hidden;text-overflow:ellipsis;white-space:nowrap;min-width:0}
.mt-8{margin-top:8px}.mt-12{margin-top:12px}
.tone-ok{color:var(--ok-fg)}.tone-info{color:var(--info-fg)}.tone-warn{color:var(--warn-fg)}.tone-err{color:var(--err-fg)}.tone-off{color:var(--fg-subtle)}
.divider{height:1px;border:0;margin:0;background:var(--border)}
.kbd{display:inline-flex;align-items:center;height:16px;padding:0 4px;border:1px solid var(--border-strong);border-radius:var(--radius-sm);color:var(--fg-subtle);font-family:var(--font-mono);font-size:10.5px}
.mobile-only{display:none!important}

/* Buttons */
.btn{display:inline-flex;align-items:center;justify-content:center;gap:6px;height:28px;padding:0 10px;border:1px solid var(--border-strong);border-radius:var(--radius);background:var(--bg-raised);color:var(--fg);font-size:12.5px;font-weight:500;line-height:1;white-space:nowrap;cursor:pointer;user-select:none;transition:background-color .1s ease,border-color .1s ease,color .1s ease}
.btn:hover:not(:disabled){background:var(--bg-hover);border-color:var(--border-hover);color:var(--fg-strong)}
.btn:disabled{opacity:.45;cursor:not-allowed}
.btn.is-active{background:var(--bg-selected);border-color:var(--border-hover);color:var(--fg-strong)}
.btn-primary{background:var(--primary-bg);border-color:var(--primary-bg);color:var(--primary-fg)}
.btn-primary:hover:not(:disabled){background:var(--primary-hover);border-color:var(--primary-hover);color:var(--primary-fg)}
.btn-ghost{background:transparent;border-color:transparent;color:var(--fg-muted)}
.btn-ghost:hover:not(:disabled){background:var(--bg-hover);border-color:transparent;color:var(--fg-strong)}
.btn-danger{color:var(--err-fg)}
.btn-danger:hover:not(:disabled){background:var(--err-bg);border-color:var(--err-border);color:var(--err-fg)}
.btn-sm{height:24px;padding:0 8px;gap:4px;font-size:12px}
.btn-icon{width:28px;padding:0}.btn-icon.btn-sm{width:24px}

/* Forms */
.input,.select,.textarea{width:100%;min-width:0;height:28px;padding:0 8px;border:1px solid var(--border-strong);border-radius:var(--radius);background:var(--bg-input);color:var(--fg);font-size:12.5px;outline:none;transition:border-color .1s ease}
.input::placeholder,.textarea::placeholder{color:var(--fg-faint)}
.input:hover,.select:hover,.textarea:hover{border-color:var(--border-hover)}
.input:focus,.select:focus,.textarea:focus{border-color:var(--fg-subtle)}
.input-sm{height:24px;font-size:12px}
.select{appearance:none;padding-right:26px;background-image:url("data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' width='16' height='16' viewBox='0 0 24 24' fill='none' stroke='%2371717a' stroke-width='1.75' stroke-linecap='round' stroke-linejoin='round'%3E%3Cpath d='m6 9 6 6 6-6'/%3E%3C/svg%3E");background-repeat:no-repeat;background-position:right 6px center;cursor:pointer}
.textarea{height:auto;min-height:72px;padding:6px 8px;line-height:1.5;resize:vertical}
input[type='file']{font-size:12px;color:var(--fg-muted);min-width:0;flex:1}
input[type='file']::file-selector-button{height:28px;margin-right:8px;padding:0 10px;border:1px solid var(--border-strong);border-radius:var(--radius);background:var(--bg-raised);color:var(--fg);font:inherit;cursor:pointer}
input[type='file']::file-selector-button:hover{background:var(--bg-hover);border-color:var(--border-hover)}
.field{display:flex;flex-direction:column;gap:4px;min-width:0}
.field>label,.field-label{font-size:11.5px;font-weight:500;color:var(--fg-muted)}
.field-hint{font-size:11px;color:var(--fg-subtle)}
.form-grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(190px,1fr));gap:12px;align-items:end}
.form-grid.cols-2{grid-template-columns:repeat(2,minmax(0,1fr))}
.form-grid.cols-3{grid-template-columns:repeat(3,minmax(0,1fr))}
.span-2{grid-column:span 2}.span-all{grid-column:1/-1}
.check{display:inline-flex;align-items:center;gap:6px;font-size:12px;color:var(--fg-muted);cursor:pointer;user-select:none;white-space:nowrap}
.input-group{display:flex;gap:6px;min-width:0}.input-group>.input{flex:1}
.search{position:relative;display:flex;align-items:center;min-width:0}
.search>.ic{position:absolute;left:8px;color:var(--fg-subtle);pointer-events:none}
.search>.input{padding-left:28px;padding-right:28px}
.search>.search-clear{position:absolute;right:2px}

/* Status & tags */
.dot{display:inline-block;width:6px;height:6px;border-radius:50%;background:var(--off);flex:none}
.dot.tone-ok,.tone-ok>.dot{background:var(--ok)}
.dot.tone-info,.tone-info>.dot{background:var(--info)}
.dot.tone-warn,.tone-warn>.dot{background:var(--warn)}
.dot.tone-err,.tone-err>.dot{background:var(--err)}
.dot.tone-off,.tone-off>.dot{background:var(--off)}
.status{display:inline-flex;align-items:center;gap:6px;font-family:var(--font-mono);font-variant-numeric:tabular-nums;font-size:11.5px;color:var(--fg);white-space:nowrap}
.status.tone-off{color:var(--fg-subtle)}
.tag{display:inline-flex;align-items:center;gap:4px;height:18px;padding:0 6px;border:1px solid var(--border-strong);border-radius:var(--radius-sm);color:var(--fg-muted);font-size:11px;line-height:1;white-space:nowrap}
.tag.mono{font-size:10.5px}
.tag.tone-ok{color:var(--ok-fg)}
.tag.tone-warn{color:var(--warn-fg);border-color:var(--warn-border)}
.tag.tone-err{color:var(--err-fg);border-color:var(--err-border)}

/* Banners & toast */
.banner{display:flex;align-items:center;gap:8px;padding:8px 12px;border:1px solid var(--border);border-radius:var(--radius);background:var(--bg-subtle);color:var(--fg);font-size:12.5px}
.banner.warn{border-color:var(--warn-border)}.banner.warn>.ic{color:var(--warn-fg)}
.banner.err{border-color:var(--err-border);background:var(--err-bg)}.banner.err>.ic{color:var(--err-fg)}
.banner.ok>.ic{color:var(--ok-fg)}
.toast{position:fixed;right:16px;bottom:16px;z-index:100;display:flex;align-items:center;gap:8px;max-width:min(440px,calc(100vw - 32px));padding:8px 12px;border:1px solid var(--border-strong);border-radius:var(--radius);background:var(--bg-raised);color:var(--fg-strong);font-size:12.5px}
.toast>.ic{color:var(--fg-muted)}

/* Panels, kv, code, progress */
.panel{border:1px solid var(--border);border-radius:var(--radius);background:var(--bg-raised);min-width:0}
.panel-head{display:flex;align-items:center;gap:8px;min-height:40px;padding:6px 12px 6px 16px;border-bottom:1px solid var(--border)}
.panel-title{font-size:13px;font-weight:600;color:var(--fg-strong);white-space:nowrap}
.panel-desc{font-size:12px;color:var(--fg-muted)}
.panel-body{padding:12px 16px}
.panel-sub{padding:12px 16px;border-top:1px solid var(--border)}
.panel-foot{display:flex;align-items:center;flex-wrap:wrap;gap:8px;padding:10px 16px;border-top:1px solid var(--border)}
.panel-grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(400px,1fr));gap:12px}
.section-label{display:flex;align-items:center;justify-content:space-between;gap:8px;margin-bottom:8px;font-size:11.5px;font-weight:500;color:var(--fg-subtle)}
.kv{display:grid;grid-template-columns:minmax(118px,max-content) minmax(0,1fr);margin:0;font-size:12.5px}
.kv>dt,.kv>dd{margin:0;padding:5px 0;border-bottom:1px solid var(--border-subtle);min-width:0}
.kv>dt{padding-right:16px;color:var(--fg-subtle);white-space:nowrap}
.kv>dd{color:var(--fg);overflow-wrap:anywhere}
.kv>dt:last-of-type,.kv>dd:last-of-type{border-bottom:0}
.code{margin:0;padding:10px 12px;border:1px solid var(--border);border-radius:var(--radius);background:var(--bg-inset);color:var(--fg);font-family:var(--font-mono);font-size:12px;line-height:1.55;white-space:pre-wrap;overflow:auto;overflow-wrap:anywhere}
.code.tall{max-height:360px}.code.short{max-height:160px}
.prog-track{width:100%;height:6px;border:1px solid var(--border);border-radius:2px;background:var(--bg-inset);overflow:hidden}
.prog-fill{height:100%;width:0%;background:var(--ok);transition:width .12s ease}

/* Segmented filter */
.seg{display:inline-flex;gap:2px;padding:2px;border:1px solid var(--border-strong);border-radius:var(--radius);background:var(--bg-raised);flex:none}
.seg-item{display:inline-flex;align-items:center;gap:6px;height:22px;padding:0 8px;border:0;border-radius:var(--radius-sm);background:transparent;color:var(--fg-muted);font-size:12px;cursor:pointer;white-space:nowrap}
.seg-item:hover{color:var(--fg-strong)}
.seg-item.active{background:var(--bg-selected);color:var(--fg-strong)}
.seg-item .n{font-family:var(--font-mono);font-variant-numeric:tabular-nums;font-size:11px;color:var(--fg-subtle)}

/* Table */
.table{width:100%;border-collapse:separate;border-spacing:0;font-size:12.5px;font-variant-numeric:tabular-nums}
.table th{position:sticky;top:0;z-index:1;height:32px;padding:0 12px;border-bottom:1px solid var(--border);background:var(--bg-raised);color:var(--fg-subtle);font-size:11.5px;font-weight:500;text-align:left;white-space:nowrap}
.table td{height:34px;padding:5px 12px;border-bottom:1px solid var(--border-subtle);color:var(--fg);vertical-align:middle}
.table tbody tr:last-child td{border-bottom:0}
.table tbody tr:hover td{background:var(--bg-hover)}
.table tr.clickable{cursor:pointer}
.table tr.is-selected td,.table tr.is-selected:hover td{background:var(--bg-selected)}
.table tr.is-selected td:first-child{position:relative}
.table tr.is-selected td:first-child::before{content:'';position:absolute;left:0;top:0;bottom:0;width:2px;background:var(--fg-strong)}
.table .col-shrink{width:1%;white-space:nowrap}
.table .col-msg{max-width:0;width:55%;min-width:180px}
.table td.empty{height:auto;padding:32px 16px;text-align:center;color:var(--fg-subtle)}

/* Shell */
.shell{display:grid;grid-template-columns:var(--sidebar-w) minmax(0,1fr);height:100vh;height:100dvh;overflow:hidden}
.sidebar{display:flex;flex-direction:column;min-height:0;border-right:1px solid var(--border);background:var(--bg-subtle)}
.sidebar-head{display:flex;align-items:center;gap:8px;height:var(--head-h);padding:0 8px 0 12px;border-bottom:1px solid var(--border);flex:none}
.brand-mark{display:grid;place-items:center;width:22px;height:22px;border:1px solid var(--border-strong);border-radius:var(--radius-sm);color:var(--fg-strong);flex:none}
.brand-name{font-size:13px;font-weight:600;color:var(--fg-strong)}
.sidebar-scroll{flex:1;overflow:auto;padding:6px 8px 12px}
.sidebar-label{display:flex;align-items:center;justify-content:space-between;gap:8px;padding:12px 8px 4px;font-size:11px;font-weight:500;color:var(--fg-subtle)}
.nav-item{display:flex;align-items:center;gap:8px;width:100%;height:28px;padding:0 8px;border:0;border-radius:var(--radius);background:transparent;color:var(--fg-muted);font-size:12.5px;text-align:left;cursor:pointer}
.nav-item:hover{background:var(--bg-hover);color:var(--fg-strong)}
.nav-item.active{background:var(--bg-selected);color:var(--fg-strong)}
.nav-item .nav-meta{margin-left:auto;font-family:var(--font-mono);font-variant-numeric:tabular-nums;font-size:11px;color:var(--fg-subtle)}
.sub-row{display:flex;align-items:center;gap:8px;padding:4px 8px;font-size:12px;color:var(--fg-muted)}
.sub-row .sub-val{margin-left:auto;font-family:var(--font-mono);font-variant-numeric:tabular-nums;font-size:11px;color:var(--fg);max-width:120px;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.sidebar-foot{display:flex;align-items:center;gap:6px;padding:8px;border-top:1px solid var(--border);flex:none}
.avatar{display:grid;place-items:center;width:24px;height:24px;border:1px solid var(--border-strong);border-radius:var(--radius-sm);color:var(--fg-strong);font-family:var(--font-mono);font-size:10.5px;font-weight:600;flex:none}
.sidebar-backdrop{display:none}

.main{display:flex;flex-direction:column;min-width:0;min-height:0;background:var(--bg)}
.page-head{display:flex;align-items:center;gap:8px;height:var(--head-h);padding:0 12px 0 16px;border-bottom:1px solid var(--border);flex:none;min-width:0}
.page-title{font-size:13px;font-weight:600;color:var(--fg-strong);white-space:nowrap}
.crumb-sep{color:var(--fg-faint)}
.page-sub{font-size:12px;color:var(--fg-subtle);white-space:nowrap}
.page-actions{display:flex;align-items:center;gap:6px;margin-left:auto}
.statusline{display:flex;align-items:center;gap:16px;height:30px;padding:0 16px;border-bottom:1px solid var(--border);background:var(--bg-subtle);font-family:var(--font-mono);font-variant-numeric:tabular-nums;font-size:11.5px;color:var(--fg);overflow-x:auto;scrollbar-width:none;white-space:nowrap;flex:none}
.statusline::-webkit-scrollbar{display:none}
.statusline .k{color:var(--fg-subtle);margin-right:6px}
.toolbar{display:flex;align-items:center;gap:8px;min-height:44px;padding:8px 16px;border-bottom:1px solid var(--border);flex-wrap:wrap;flex:none}
.toolbar>.search{width:240px;max-width:100%}
.toolbar>.select{width:auto;max-width:160px}
.view{display:flex;flex-direction:column;flex:1;min-height:0;min-width:0}
.page-body{flex:1;min-height:0;overflow:auto;padding:16px}
.split{display:flex;flex:1;min-height:0;min-width:0}
.split-main{display:flex;flex-direction:column;flex:1;min-width:0;min-height:0}
.split-scroll{flex:1;min-height:0;overflow:auto}

/* Inspection drawer */
.drawer{display:flex;flex-direction:column;width:var(--drawer-w);min-height:0;border-left:1px solid var(--border);background:var(--bg);flex:none}
.drawer-head{display:flex;align-items:center;gap:8px;height:var(--head-h);padding:0 8px 0 16px;border-bottom:1px solid var(--border);flex:none;min-width:0}
.drawer-title{font-size:13px;font-weight:600;color:var(--fg-strong);white-space:nowrap}
.drawer-body{flex:1;min-height:0;overflow:auto}
.drawer-section{padding:12px 16px;border-bottom:1px solid var(--border)}
.drawer-section:last-child{border-bottom:0}

@media (max-width:1080px){
  .drawer{position:fixed;top:0;right:0;bottom:0;z-index:40;max-width:100vw}
}
@media (max-width:860px){
  .shell{grid-template-columns:minmax(0,1fr)}
  .sidebar{position:fixed;top:0;bottom:0;left:0;z-index:50;width:252px;transform:translateX(-100%);transition:transform .16s ease}
  .shell.nav-open .sidebar{transform:none}
  .shell.nav-open .sidebar-backdrop{display:block;position:fixed;inset:0;z-index:45;background:var(--backdrop)}
  .mobile-only{display:inline-flex!important}
  .hide-mobile{display:none!important}
  .page-head{padding-left:8px}
  .page-body{padding:12px}
  .toolbar{padding:8px 12px}
  .drawer{width:100vw;left:0}
  .panel-grid,.form-grid.cols-2,.form-grid.cols-3{grid-template-columns:minmax(0,1fr)}
  .span-2{grid-column:auto}
  .table .hide-sm{display:none}
}
</style>
</head>
<body>
<svg class="sprite" aria-hidden="true">
  <symbol id="i-activity" viewBox="0 0 24 24"><path d="M22 12h-4l-3 9L9 3l-3 9H2"/></symbol>
  <symbol id="i-alert" viewBox="0 0 24 24"><path d="m21.73 18-8-14a2 2 0 0 0-3.48 0l-8 14A2 2 0 0 0 4 21h16a2 2 0 0 0 1.73-3M12 9v4M12 17h.01"/></symbol>
  <symbol id="i-check" viewBox="0 0 24 24"><path d="M20 6 9 17l-5-5"/></symbol>
  <symbol id="i-chevron-down" viewBox="0 0 24 24"><path d="m6 9 6 6 6-6"/></symbol>
  <symbol id="i-chevron-up" viewBox="0 0 24 24"><path d="m18 15-6-6-6 6"/></symbol>
  <symbol id="i-clock" viewBox="0 0 24 24"><circle cx="12" cy="12" r="10"/><path d="M12 6v6l4 2"/></symbol>
  <symbol id="i-copy" viewBox="0 0 24 24"><rect x="8" y="8" width="14" height="14" rx="2"/><path d="M4 16c-1.1 0-2-.9-2-2V4c0-1.1.9-2 2-2h10c1.1 0 2 .9 2 2"/></symbol>
  <symbol id="i-globe" viewBox="0 0 24 24"><circle cx="12" cy="12" r="10"/><path d="M12 2a14.5 14.5 0 0 0 0 20 14.5 14.5 0 0 0 0-20M2 12h20"/></symbol>
  <symbol id="i-info" viewBox="0 0 24 24"><circle cx="12" cy="12" r="10"/><path d="M12 16v-4M12 8h.01"/></symbol>
  <symbol id="i-logs" viewBox="0 0 24 24"><path d="M13 12h8M13 18h8M13 6h8M3 12h1M3 18h1M3 6h1M8 12h1M8 18h1M8 6h1"/></symbol>
  <symbol id="i-menu" viewBox="0 0 24 24"><path d="M4 6h16M4 12h16M4 18h16"/></symbol>
  <symbol id="i-moon" viewBox="0 0 24 24"><path d="M12 3a6 6 0 0 0 9 9 9 9 0 1 1-9-9Z"/></symbol>
  <symbol id="i-play" viewBox="0 0 24 24"><path d="m6 3 14 9-14 9V3z"/></symbol>
  <symbol id="i-power" viewBox="0 0 24 24"><path d="M12 2v10M18.4 6.6a9 9 0 1 1-12.77.04"/></symbol>
  <symbol id="i-refresh" viewBox="0 0 24 24"><path d="M21 12a9 9 0 1 1-9-9c2.52 0 4.93 1 6.74 2.74L21 8M21 3v5h-5"/></symbol>
  <symbol id="i-rotate-ccw" viewBox="0 0 24 24"><path d="M3 12a9 9 0 1 0 9-9 9.75 9.75 0 0 0-6.74 2.74L3 8M3 3v5h5"/></symbol>
  <symbol id="i-save" viewBox="0 0 24 24"><path d="M15.2 3a2 2 0 0 1 1.4.6l3.8 3.8a2 2 0 0 1 .6 1.4V19a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2V5a2 2 0 0 1 2-2zM17 21v-7a1 1 0 0 0-1-1H8a1 1 0 0 0-1 1v7M7 3v4a1 1 0 0 0 1 1h7"/></symbol>
  <symbol id="i-search" viewBox="0 0 24 24"><circle cx="11" cy="11" r="8"/><path d="m21 21-4.3-4.3"/></symbol>
  <symbol id="i-send" viewBox="0 0 24 24"><path d="m22 2-7 20-4-9-9-4Z"/><path d="M22 2 11 13"/></symbol>
  <symbol id="i-settings" viewBox="0 0 24 24"><path d="M21 4h-7M10 4H3M21 12h-9M8 12H3M21 20h-5M12 20H3M14 2v4M8 10v4M16 18v4"/></symbol>
  <symbol id="i-sun" viewBox="0 0 24 24"><circle cx="12" cy="12" r="4"/><path d="M12 2v2M12 20v2M4.93 4.93l1.41 1.41M17.66 17.66l1.41 1.41M2 12h2M20 12h2M6.34 17.66l-1.41 1.41M19.07 4.93l-1.41 1.41"/></symbol>
  <symbol id="i-terminal" viewBox="0 0 24 24"><path d="m4 17 6-6-6-6M12 19h8"/></symbol>
  <symbol id="i-trash" viewBox="0 0 24 24"><path d="M3 6h18M19 6v14c0 1-1 2-2 2H7c-1 0-2-1-2-2V6M8 6V4c0-1 1-2 2-2h4c1 0 2 1 2 2v2"/></symbol>
  <symbol id="i-upload" viewBox="0 0 24 24"><path d="M21 15v4a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2v-4m14-7-5-5-5 5M12 3v12"/></symbol>
  <symbol id="i-wifi" viewBox="0 0 24 24"><path d="M12 20h.01M2 8.82a15 15 0 0 1 20 0M5 12.86a10 10 0 0 1 14 0M8.5 16.43a5 5 0 0 1 7 0"/></symbol>
  <symbol id="i-x" viewBox="0 0 24 24"><path d="M18 6 6 18M6 6l12 12"/></symbol>
  <symbol id="i-zap" viewBox="0 0 24 24"><path d="M13 2 3 14h9l-1 8 10-12h-9l1-8z"/></symbol>
</svg>

<div id="toast" class="toast" role="status" aria-live="polite" hidden>
  <svg class="ic" width="16" height="16"><use href="#i-info"/></svg>
  <span id="toast_txt"></span>
</div>

<div class="shell" id="shell">
  <div class="sidebar-backdrop" onclick="setNav(false)"></div>

  <aside class="sidebar" aria-label="Primary">
    <div class="sidebar-head">
      <span class="brand-mark"><svg class="ic" width="16" height="16" viewBox="0 0 24 24"><path d="M5.5 5.25H18.5C19.33 5.25 20 5.92 20 6.75V15.75C20 16.58 19.33 17.25 18.5 17.25H10.2L6.25 20.1V17.25H5.5C4.67 17.25 4 16.58 4 15.75V6.75C4 5.92 4.67 5.25 5.5 5.25Z"/><path d="M7.75 9.25L10.35 11.4L7.75 13.55M12.1 13.5H15.9"/><circle cx="16.4" cy="8.9" r="1.55" fill="#10b981" stroke="none"/></svg></span>
      <span class="brand-name">T-Call Relay</span>
      <span class="spacer"></span>
      <button type="button" class="btn btn-ghost btn-icon btn-sm mobile-only" onclick="setNav(false)" aria-label="Close navigation" title="Close navigation">
        <svg class="ic" width="16" height="16"><use href="#i-x"/></svg>
      </button>
    </div>

    <nav class="sidebar-scroll">
      <button type="button" class="nav-item active" data-tab="overview" onclick="setTab('overview')">
        <svg class="ic" width="16" height="16"><use href="#i-activity"/></svg><span>Overview</span>
      </button>
      <button type="button" class="nav-item" data-tab="logs" onclick="setTab('logs')">
        <svg class="ic" width="16" height="16"><use href="#i-logs"/></svg><span>Logs</span>
        <span class="nav-meta" id="nav_log_count">0</span>
      </button>
      <button type="button" class="nav-item" data-tab="console" onclick="setTab('console')">
        <svg class="ic" width="16" height="16"><use href="#i-terminal"/></svg><span>Console</span>
      </button>
      <button type="button" class="nav-item" data-tab="config" onclick="setTab('config')">
        <svg class="ic" width="16" height="16"><use href="#i-settings"/></svg><span>Config</span>
      </button>
      <button type="button" class="nav-item" data-tab="firmware" onclick="setTab('firmware')">
        <svg class="ic" width="16" height="16"><use href="#i-upload"/></svg><span>Firmware</span>
      </button>

      <div class="sidebar-label"><span>Subsystems</span><span class="mono" id="sb_board">—</span></div>
      <div class="sub-row"><span class="dot" id="dot_sim"></span><span>SIM</span><span class="sub-val" id="sb_sim">—</span></div>
      <div class="sub-row"><span class="dot" id="dot_net"></span><span>Cell</span><span class="sub-val" id="sb_net">—</span></div>
      <div class="sub-row"><span class="dot" id="dot_ws"></span><span>Server</span><span class="sub-val" id="sb_ws">—</span></div>
      <div class="sub-row"><span class="dot" id="dot_ntp"></span><span>NTP</span><span class="sub-val" id="sb_ntp">—</span></div>
      <div class="sub-row"><span class="dot" id="dot_pwr"></span><span>Power</span><span class="sub-val" id="sb_pwr">—</span></div>
    </nav>

    <div class="sidebar-foot">
      <span class="avatar" id="sb_avatar">TC</span>
      <div class="grow">
        <div class="sm mono truncate" id="sb_node">tcall</div>
        <div class="xs subtle mono truncate" id="sb_fw">—</div>
      </div>
      <button type="button" class="btn btn-ghost btn-icon btn-sm" id="btn_theme" onclick="toggleTheme()" title="Toggle theme" aria-label="Toggle theme">
        <svg class="ic" width="16" height="16"><use id="theme_ic" href="#i-sun"/></svg>
      </button>
      <button type="button" class="btn btn-ghost btn-icon btn-sm" onclick="refreshActive()" title="Refresh" aria-label="Refresh">
        <svg class="ic" width="16" height="16"><use href="#i-refresh"/></svg>
      </button>
    </div>
  </aside>

  <main class="main">
    <header class="page-head">
      <button type="button" class="btn btn-ghost btn-icon mobile-only" onclick="setNav(true)" aria-label="Open navigation">
        <svg class="ic" width="16" height="16"><use href="#i-menu"/></svg>
      </button>
      <span class="page-title" id="hdr_title">Overview</span>
      <span class="crumb-sep hide-mobile">/</span>
      <span class="page-sub mono truncate hide-mobile" id="hdr_sub">loading telemetry</span>
      <div class="page-actions">
        <span class="status hide-mobile" id="hdr_link"><span class="dot"></span>—</span>
        <button type="button" class="btn btn-sm" onclick="refreshActive()" title="Refresh telemetry">
          <svg class="ic" width="14" height="14"><use href="#i-refresh"/></svg>
          <span class="hide-mobile">Refresh</span>
        </button>
      </div>
    </header>

    <div class="statusline" id="statusline">
      <span><span class="k">SIM</span><span id="sl_sim">—</span></span>
      <span><span class="k">CSQ</span><span id="sl_csq">—</span></span>
      <span><span class="k">RSSI</span><span id="sl_dbm">—</span></span>
      <span><span class="k">CREG</span><span id="sl_creg">—</span></span>
      <span><span class="k">OPER</span><span id="sl_oper">—</span></span>
      <span><span class="k">CPMS</span><span id="sl_cpms">—</span></span>
      <span><span class="k">PWR</span><span id="sl_pwr">—</span></span>
      <span><span class="k">LAN</span><span id="sl_ip">—</span></span>
      <span><span class="k">HEAP</span><span id="sl_heap">—</span></span>
      <span><span class="k">UP</span><span id="sl_up">—</span></span>
    </div>

    <div id="setup_lock_banner" class="banner" hidden style="margin:12px 16px 0;border-color:var(--warn,#d97706);flex-wrap:wrap;gap:10px">
      <svg class="ic" width="16" height="16"><use href="#i-info"/></svg>
      <div class="grow sm">
        <strong>First-run security lock:</strong> Set a Web UI admin password (user <code>admin</code>, min 8 characters) to unlock Config, Console, Logs, and OTA updates.
      </div>
      <form class="row wrap gap-6" onsubmit="event.preventDefault();initFirstRunPassword()" style="align-items:center">
        <input class="input mono" id="setup_webpass" type="password" minlength="8" autocomplete="new-password" placeholder="Admin password (min 8 chars)" style="min-width:210px">
        <button type="submit" class="btn btn-sm btn-primary" id="btn_setup_pass">Set password &amp; unlock</button>
        <span class="xs mono muted" id="setup_pass_msg"></span>
      </form>
    </div>

    <div id="ota_pending_banner" class="banner" hidden style="margin:12px 16px 0;border-color:var(--warn,#d97706);flex-wrap:wrap;gap:10px">
      <svg class="ic" width="16" height="16"><use href="#i-info"/></svg>
      <div class="grow sm mono" id="ota_pending_txt">OTA pending verification: automatic rollback is armed. Rebooting now will roll back to the previous firmware.</div>
      <div class="row wrap gap-6">
        <button type="button" class="btn btn-sm btn-primary" data-diag onclick="runOtaAction('confirm_ota')">Keep this firmware</button>
        <button type="button" class="btn btn-sm btn-danger" id="btn_ota_rb_banner" data-diag onclick="runOtaAction('rollback_ota')">Roll back</button>
      </div>
    </div>

    <!-- OVERVIEW -->
    <section class="view" id="view-overview">
      <div class="page-body">
        <div class="stack gap-12">
          <div id="ov_banner" class="banner" hidden>
            <svg class="ic" width="16" height="16"><use href="#i-info"/></svg>
            <span class="grow mono sm truncate" id="ov_banner_txt"></span>
            <button type="button" class="btn btn-sm" onclick="setTab('console')">Open console</button>
            <button type="button" class="btn btn-ghost btn-icon btn-sm" onclick="hideEl('ov_banner')" aria-label="Dismiss"><svg class="ic" width="14" height="14"><use href="#i-x"/></svg></button>
          </div>

          <div id="sms_alert_banner" class="banner" style="border-color:var(--warn,#d97706)" hidden>
            <svg class="ic" width="16" height="16"><use href="#i-info"/></svg>
            <span class="grow mono sm" id="sms_alert_txt"></span>
            <button type="button" class="btn btn-sm" onclick="setTab('config')">Check config</button>
          </div>

          <div class="panel-grid">
            <section class="panel">
              <div class="panel-head">
                <span class="panel-title">SIM800 &amp; cellular</span>
                <span class="spacer"></span>
                <span class="status" id="ov_sim_st"><span class="dot"></span>—</span>
              </div>
              <div class="panel-body">
                <dl class="kv">
                  <dt>Modem UART</dt><dd class="mono" id="st_uart">—</dd>
                  <dt>SIM PIN (CPIN)</dt><dd class="mono" id="st_cpin">—</dd>
                  <dt>Carrier / CREG</dt><dd class="mono" id="st_carrier">—</dd>
                  <dt>Signal (CSQ)</dt><dd class="mono" id="st_signal">—</dd>
                  <dt>IMSI</dt><dd class="mono" id="st_imsi">—</dd>
                  <dt>ICCID</dt><dd class="mono" id="st_iccid">—</dd>
                  <dt>IMEI</dt><dd class="mono" id="st_imei">—</dd>
                  <dt>SIM slots</dt><dd class="mono" id="st_slots">—</dd>
                </dl>
              </div>
            </section>

            <section class="panel">
              <div class="panel-head">
                <span class="panel-title">Power &amp; PMU</span>
                <span class="spacer"></span>
                <span class="status" id="ov_pwr_st"><span class="dot"></span>—</span>
              </div>
              <div class="panel-body">
                <dl class="kv">
                  <dt>Board / PMU</dt><dd class="mono" id="st_pmu">—</dd>
                  <dt>Power source</dt><dd class="mono" id="st_pwr_src">—</dd>
                  <dt>Battery</dt><dd class="mono" id="st_bat">—</dd>
                  <dt>VBUS rail</dt><dd class="mono" id="st_vbus">—</dd>
                  <dt>SIM800 VBAT</dt><dd class="mono" id="st_vbat">—</dd>
                  <dt>Last power URC</dt><dd class="mono" id="st_pwr_urc">—</dd>
                  <dt>Hostname</dt><dd class="mono" id="st_host">—</dd>
                  <dt>MAC address</dt><dd class="mono" id="st_mac">—</dd>
                  <dt>Rescue AP</dt><dd class="mono" id="st_ap">—</dd>
                </dl>
              </div>
            </section>

            <section class="panel">
              <div class="panel-head">
                <span class="panel-title">Network &amp; relay server</span>
                <span class="spacer"></span>
                <span class="status" id="ov_ws_st"><span class="dot"></span>—</span>
              </div>
              <div class="panel-body">
                <dl class="kv">
                  <dt>Wi-Fi / RSSI</dt><dd class="mono" id="st_wifi">—</dd>
                  <dt>LAN IP</dt><dd class="mono" id="st_ip">—</dd>
                  <dt>IPv6</dt><dd class="mono" id="st_ipv6">—</dd>
                  <dt>Gateway / mask</dt><dd class="mono" id="st_gw">—</dd>
                  <dt>Active DNS</dt><dd class="mono" id="st_dns">—</dd>
                  <dt>WS endpoint</dt><dd class="mono" id="st_ws_url">—</dd>
                  <dt>TLS / CAs</dt><dd class="mono" id="st_tls">—</dd>
                  <dt>Last WS status</dt><dd class="mono" id="st_ws_err">—</dd>
                  <dt>System clock</dt><dd class="mono" id="st_time">—</dd>
                </dl>
              </div>
            </section>

            <section class="panel">
              <div class="panel-head">
                <span class="panel-title">Watchdog &amp; runtime</span>
                <span class="spacer"></span>
                <span class="status tone-ok"><span class="dot"></span>WDT 30s</span>
              </div>
              <div class="panel-body">
                <dl class="kv">
                  <dt>Boot reason</dt><dd class="mono" id="wd_boot">—</dd>
                  <dt>AT fail streak</dt><dd class="mono" id="wd_streak">—</dd>
                  <dt>Hard / cell resets</dt><dd class="mono" id="wd_resets">—</dd>
                  <dt>Last WDT event</dt><dd class="mono" id="wd_event">—</dd>
                  <dt>Uptime</dt><dd class="mono" id="wd_up">—</dd>
                  <dt>Heap (free/min/max)</dt><dd class="mono" id="wd_heap">—</dd>
                  <dt>NVS flash entries</dt><dd class="mono" id="wd_nvs">—</dd>
                  <dt>Boot (HTTP/NTP/WS)</dt><dd class="mono" id="wd_boot_ms">—</dd>
                  <dt>Loop / HB / WS</dt><dd class="mono" id="wd_perf">—</dd>
                </dl>
              </div>
              <div class="panel-foot">
                <button type="button" class="btn btn-sm" data-diag onclick="runDiag('locate_blink',true)" title="Blink onboard LED rapidly for 20s to physically locate this board">
                  <svg class="ic" width="14" height="14"><use href="#i-zap"/></svg>Locate (Blink)
                </button>
                <button type="button" class="btn btn-sm" data-diag onclick="runDiag('pulse_pwkey',true)">
                  <svg class="ic" width="14" height="14"><use href="#i-zap"/></svg>Pulse PWKEY
                </button>
                <button type="button" class="btn btn-sm" data-diag onclick="runDiag('poll_sms',true)">Poll SMS</button>
                <button type="button" class="btn btn-sm" data-diag onclick="runDiag('sync_ntp',true)">
                  <svg class="ic" width="14" height="14"><use href="#i-clock"/></svg>Sync NTP
                </button>
                <span class="spacer"></span>
                <button type="button" class="btn btn-sm" id="btn_cooldown" data-diag onclick="toggleModemCooldown()" title="Power off SIM800 for 5 minutes (full RF/SIM cool-down) then auto-resume">
                  <svg class="ic" width="14" height="14"><use href="#i-clock"/></svg><span id="btn_cooldown_lbl">Pause SIM800 (5m)</span>
                </button>
                <button type="button" class="btn btn-sm btn-danger" data-diag onclick="runDiag('hard_reset',true)">
                  <svg class="ic" width="14" height="14"><use href="#i-rotate-ccw"/></svg>Hard-reset SIM800
                </button>
                <button type="button" class="btn btn-sm btn-danger" id="btn_reboot_esp" data-diag onclick="runDiag('reboot_esp',true)" title="Reboot ESP32">
                  <svg class="ic" width="14" height="14"><use href="#i-power"/></svg><span id="btn_reboot_lbl">Reboot</span>
                </button>
              </div>
            </section>
          </div>
        </div>
      </div>
    </section>

    <!-- LOGS: Filterable log table + right-hand inspection drawer -->
    <section class="view" id="view-logs" hidden>
      <div class="toolbar">
        <div class="search">
          <svg class="ic" width="14" height="14"><use href="#i-search"/></svg>
          <input class="input" id="log_q" placeholder="Filter tag, message or seq" aria-label="Filter logs" oninput="onLogFilter()">
          <button type="button" class="btn btn-ghost btn-icon btn-sm search-clear" id="log_q_clr" onclick="clearLogQuery()" aria-label="Clear filter" hidden>
            <svg class="ic" width="14" height="14"><use href="#i-x"/></svg>
          </button>
        </div>
        <select class="select mono" id="log_tag" aria-label="Filter by tag" onchange="onLogFilter()">
          <option value="">All tags</option>
        </select>
        <div class="seg" role="group" aria-label="Filter by category" id="log_seg">
          <button type="button" class="seg-item active" data-cat="all" onclick="setLogCat('all')">All <span class="n" id="lc_all">0</span></button>
          <button type="button" class="seg-item" data-cat="link" onclick="setLogCat('link')"><span class="dot tone-info"></span>Link <span class="n" id="lc_link">0</span></button>
          <button type="button" class="seg-item" data-cat="modem" onclick="setLogCat('modem')"><span class="dot tone-ok"></span>Modem <span class="n" id="lc_modem">0</span></button>
          <button type="button" class="seg-item" data-cat="system" onclick="setLogCat('system')"><span class="dot tone-off"></span>System <span class="n" id="lc_system">0</span></button>
          <button type="button" class="seg-item" data-cat="issues" onclick="setLogCat('issues')"><span class="dot tone-err"></span>Issues <span class="n" id="lc_issues">0</span></button>
        </div>
        <label class="check"><input type="checkbox" id="log_auto" checked>Auto 5s</label>
        <button type="button" class="btn btn-sm btn-danger" data-diag onclick="clearLogs()" title="Clear ring buffer">
          <svg class="ic" width="14" height="14"><use href="#i-trash"/></svg>Clear
        </button>
        <span class="spacer"></span>
        <span class="xs subtle hide-mobile"><span class="kbd">↑</span> <span class="kbd">↓</span> step &nbsp;<span class="kbd">Esc</span> close</span>
      </div>

      <div class="split" id="logs_split">
        <div class="split-main">
          <div class="split-scroll">
            <table class="table">
              <thead>
                <tr>
                  <th class="col-shrink">Seq</th>
                  <th class="col-shrink">Time</th>
                  <th class="col-shrink">Tag</th>
                  <th class="col-msg">Message</th>
                </tr>
              </thead>
              <tbody id="log_tbody">
                <tr><td colspan="4" class="empty">Loading event ring buffer...</td></tr>
              </tbody>
            </table>
          </div>
        </div>

        <aside class="drawer" id="log_drawer" aria-label="Event inspector" hidden>
          <div class="drawer-head">
            <span class="drawer-title">Event</span>
            <span class="mono xs subtle" id="dr_seq">#0</span>
            <span class="spacer"></span>
            <button type="button" class="btn btn-ghost btn-icon btn-sm" id="dr_prev" onclick="stepLog(-1)" title="Previous (Up)" aria-label="Previous event">
              <svg class="ic" width="16" height="16"><use href="#i-chevron-up"/></svg>
            </button>
            <button type="button" class="btn btn-ghost btn-icon btn-sm" id="dr_next" onclick="stepLog(1)" title="Next (Down)" aria-label="Next event">
              <svg class="ic" width="16" height="16"><use href="#i-chevron-down"/></svg>
            </button>
            <button type="button" class="btn btn-ghost btn-icon btn-sm" onclick="closeDrawer()" title="Close (Esc)" aria-label="Close inspector">
              <svg class="ic" width="16" height="16"><use href="#i-x"/></svg>
            </button>
          </div>
          <div class="drawer-body">
            <div class="drawer-section">
              <div class="section-label">
                <span class="status" id="dr_status"><span class="dot"></span>—</span>
                <span class="tag mono" id="dr_cat">—</span>
              </div>
              <dl class="kv">
                <dt>Sequence</dt><dd class="mono" id="dr_k_seq">—</dd>
                <dt>Timestamp</dt><dd class="mono" id="dr_k_time">—</dd>
                <dt>Tag</dt><dd class="mono" id="dr_k_tag">—</dd>
                <dt>Severity</dt><dd class="mono" id="dr_k_sev">—</dd>
                <dt>Node ID</dt><dd class="mono" id="dr_k_node">—</dd>
                <dt>Last WS status</dt><dd class="mono" id="dr_k_ws">—</dd>
              </dl>
            </div>
            <div class="drawer-section">
              <div class="section-label">
                <span>Message</span>
                <button type="button" class="btn btn-ghost btn-icon btn-sm" onclick="copyById('dr_msg','message')" title="Copy message" aria-label="Copy message">
                  <svg class="ic" width="14" height="14"><use href="#i-copy"/></svg>
                </button>
              </div>
              <pre class="code" id="dr_msg"></pre>
            </div>
            <div class="drawer-section">
              <div class="section-label">
                <span>Raw line</span>
                <button type="button" class="btn btn-ghost btn-icon btn-sm" onclick="copyById('dr_raw','raw line')" title="Copy raw line" aria-label="Copy raw line">
                  <svg class="ic" width="14" height="14"><use href="#i-copy"/></svg>
                </button>
              </div>
              <pre class="code" id="dr_raw"></pre>
            </div>
          </div>
        </aside>
      </div>
    </section>

    <!-- CONSOLE: SIM800 AT/USSD/SMS + Network & TLS Troubleshooter -->
    <section class="view" id="view-console" hidden>
      <div class="page-body">
        <div class="stack gap-16 constrain">
          <section class="panel">
            <div class="panel-head">
              <span class="panel-title">SIM800 console</span>
              <span class="panel-desc hide-mobile">Raw AT commands, USSD, carrier test SMS and hardware suite</span>
            </div>
            <div class="panel-body stack gap-12">
              <div class="input-group">
                <input class="input mono" id="diag_input" value="ATI" placeholder="AT command or USSD code (e.g. AT+CSQ, *100#)" aria-label="AT or USSD command">
                <button type="button" class="btn btn-primary" data-diag onclick="runDiag('at')">
                  <svg class="ic" width="14" height="14"><use href="#i-terminal"/></svg>Send AT
                </button>
                <button type="button" class="btn" data-diag onclick="runDiag('ussd')">Send USSD</button>
              </div>
              <div class="row wrap gap-4" id="at_presets"></div>
              <div class="row wrap gap-6">
                <button type="button" class="btn btn-sm btn-primary" data-diag onclick="runDiag('full_diag')">
                  <svg class="ic" width="14" height="14"><use href="#i-play"/></svg>Full SIM diagnostic
                </button>
                <button type="button" class="btn btn-sm" data-diag onclick="runDiag('poll_sms')">Poll unread SMS</button>
                <button type="button" class="btn btn-sm" data-diag onclick="runDiag('pulse_pwkey')">Pulse PWKEY</button>
                <button type="button" class="btn btn-sm btn-danger" data-diag onclick="runDiag('hard_reset')">Hard-reset SIM800</button>
              </div>
              <hr class="divider">
              <div class="form-grid">
                <div class="field">
                  <label for="sms_to">Direct test SMS recipient</label>
                  <input class="input mono" id="sms_to" placeholder="+447700900000">
                </div>
                <div class="field span-2">
                  <label for="sms_txt">Message body</label>
                  <div class="input-group">
                    <input class="input" id="sms_txt" placeholder="Test SMS from T-Call">
                    <button type="button" class="btn" data-diag onclick="runDiag('send_sms')">
                      <svg class="ic" width="14" height="14"><use href="#i-send"/></svg>Send SMS
                    </button>
                  </div>
                </div>
              </div>
            </div>
            <div class="panel-sub">
              <div class="section-label">
                <span>SIM800 output</span>
                <span class="row gap-4">
                  <button type="button" class="btn btn-ghost btn-sm" onclick="copyById('diag_out','output')"><svg class="ic" width="14" height="14"><use href="#i-copy"/></svg>Copy</button>
                  <button type="button" class="btn btn-ghost btn-sm" onclick="setText('diag_out','Ready.')">Clear</button>
                </span>
              </div>
              <pre class="code tall" id="diag_out">Ready. Run an AT command, preset, or Full SIM diagnostic.</pre>
            </div>
          </section>

          <section class="panel">
            <div class="panel-head">
              <span class="panel-title">Network &amp; TLS troubleshooter</span>
              <span class="panel-desc hide-mobile">Ping, traceroute, DNS, TCP/443, X.509 chain and NTP UDP/123</span>
            </div>
            <div class="panel-body stack gap-12">
              <div class="input-group">
                <input class="input mono" id="net_target" placeholder="Target hostname or IP (e.g. sms.example.com or 1.1.1.1)" aria-label="Target host or IP">
                <button type="button" class="btn btn-primary" data-diag onclick="runNetDiag('server_diag')">
                  <svg class="ic" width="14" height="14"><use href="#i-globe"/></svg>8-step server test
                </button>
              </div>
              <div class="row wrap gap-6">
                <button type="button" class="btn btn-sm" data-diag onclick="runNetDiag('ping')">Ping</button>
                <button type="button" class="btn btn-sm" data-diag onclick="runNetDiag('traceroute')">Traceroute</button>
                <button type="button" class="btn btn-sm" data-diag onclick="runNetDiag('ntp_probe')">Probe NTP &amp; DNS</button>
                <button type="button" class="btn btn-sm" data-diag onclick="runNetDiag('sync_ntp')">Sync NTP</button>
                <button type="button" class="btn btn-sm" data-diag onclick="runNetDiag('view_logs')">Event ring report</button>
              </div>
            </div>
            <div class="panel-sub">
              <div class="section-label">
                <span>Network output</span>
                <span class="row gap-4">
                  <button type="button" class="btn btn-ghost btn-sm" onclick="copyById('net_out','report')"><svg class="ic" width="14" height="14"><use href="#i-copy"/></svg>Copy</button>
                  <button type="button" class="btn btn-ghost btn-sm" onclick="setText('net_out','Ready.')">Clear</button>
                </span>
              </div>
              <pre class="code tall" id="net_out">Ready. Run 8-step server test to verify Wi-Fi, gateway, DNS, server ping, TCP/443, TLS X.509, WebSocket and NTP.</pre>
            </div>
          </section>
        </div>
      </div>
    </section>

    <!-- CONFIG: NVS settings -->
    <section class="view" id="view-config" hidden>
      <div class="page-body">
        <form class="stack gap-12 constrain" onsubmit="event.preventDefault();saveConfig()">
          <section class="panel">
            <div class="panel-head">
              <span class="panel-title">Wi-Fi &amp; IP networking</span>
              <span class="spacer"></span>
              <button type="button" class="btn btn-sm" id="btn_scan" onclick="scanWifi()">
                <svg class="ic" width="14" height="14"><use href="#i-wifi"/></svg>Scan Wi-Fi
              </button>
            </div>
            <div class="panel-body stack gap-12">
              <div id="wifi_aps" class="row wrap gap-4" hidden></div>
              <div class="form-grid cols-2">
                <div class="field"><label for="cf_ssid">Wi-Fi SSID</label><input class="input" id="cf_ssid" placeholder="Network SSID"></div>
                <div class="field">
                  <label for="cf_pass">Wi-Fi password</label>
                  <input class="input" id="cf_pass" type="password" placeholder="Leave blank to keep existing">
                  <label class="row" style="gap:6px;align-items:center;margin-top:4px;cursor:pointer">
                    <input type="checkbox" id="cf_clear_wifi_pass">
                    <span class="sm">Clear Wi-Fi password (open network)</span>
                  </label>
                </div>
              </div>
              <div class="form-grid cols-3">
                <div class="field"><label for="cf_static_ip">Static IP</label><input class="input mono" id="cf_static_ip" placeholder="Blank = DHCP"></div>
                <div class="field"><label for="cf_gateway">Static gateway</label><input class="input mono" id="cf_gateway" placeholder="e.g. 192.168.1.1"></div>
                <div class="field"><label for="cf_subnet">Subnet mask</label><input class="input mono" id="cf_subnet" placeholder="255.255.255.0"></div>
                <div class="field"><label for="cf_dns1">Primary DNS</label><input class="input mono" id="cf_dns1" placeholder="Blank = DHCP (e.g. 1.1.1.1)"></div>
                <div class="field"><label for="cf_dns2">Secondary DNS</label><input class="input mono" id="cf_dns2" placeholder="Blank = DHCP (e.g. 8.8.8.8)"></div>
                <div class="field span-2">
                  <label for="cf_ipv6">IPv6 dual-stack (SLAAC)</label>
                  <select class="select" id="cf_ipv6">
                    <option value="1">Enabled (prefer IPv6 AAAA with automatic IPv4 fallback)</option>
                    <option value="0">Disabled (IPv4 only)</option>
                  </select>
                </div>
              </div>
            </div>
          </section>

          <section class="panel">
            <div class="panel-head"><span class="panel-title">Relay server &amp; TLS</span></div>
            <div class="panel-body stack gap-12">
              <div class="form-grid cols-2">
                <div class="field span-2"><label for="cf_ws">WebSocket URL (ws:// or wss://)</label><input class="input mono" id="cf_ws" placeholder="wss://sms.example.com/api/esp32/ws"></div>
                <div class="field span-2"><label for="cf_http">HTTP base URL (fallback &amp; OTA)</label><input class="input mono" id="cf_http" placeholder="https://sms.example.com"></div>
                <div class="field"><label for="cf_node">Node ID <span class="xs subtle">(1-19 chars: A-Z, 0-9, -, _)</span></label><input class="input mono" id="cf_node" maxlength="19" placeholder="tcall-1"></div>
                <div class="field">
                  <label for="cf_key">Server API key (X-ESP32-Key) <span class="xs subtle" id="cf_key_state"></span></label>
                  <input class="input mono" id="cf_key" type="password" placeholder="Leave blank to keep existing">
                  <label class="row" id="cf_clear_key_wrap" hidden style="gap:6px;align-items:center;margin-top:4px;cursor:pointer">
                    <input type="checkbox" id="cf_clear_key" onchange="const i=$('cf_key');if(i){i.disabled=this.checked;if(this.checked)i.value='';}">
                    <span class="sm">Clear saved API key on save</span>
                  </label>
                </div>
                <div class="field span-2">
                  <label for="cf_tls">TLS certificate verification</label>
                  <select class="select" id="cf_tls">
                    <option value="0">Strict verify (5 built-in Root CAs + optional custom CA)</option>
                    <option value="1">Skip verification (allow self-signed / any cert)</option>
                  </select>
                </div>
                <div class="field span-2">
                  <label for="cf_ca">Custom Root CA certificate (optional PEM) <span class="xs subtle" id="cf_ca_state"></span></label>
                  <textarea class="textarea mono" id="cf_ca" rows="3" placeholder="-----BEGIN CERTIFICATE-----" oninput="state.caDirty=true"></textarea>
                  <label class="row" id="cf_clear_ca_wrap" hidden style="gap:6px;align-items:center;margin-top:4px;cursor:pointer">
                    <input type="checkbox" id="cf_clear_ca">
                    <span class="sm">Clear saved custom CA on save</span>
                  </label>
                  <span class="field-hint">Built-in bundle: ISRG Root X1/X2/YE, GTS Root R1, DigiCert Global Root G2. Stored as NVS blob (up to 8 KB; to replace a CA over 4 KB, clear it first).</span>
                </div>
              </div>
            </div>
          </section>

          <section class="panel">
            <div class="panel-head"><span class="panel-title">Time, SIM &amp; hardware</span></div>
            <div class="panel-body">
              <div class="form-grid cols-3">
                <div class="field"><label for="cf_ntp1">Primary NTP</label><input class="input mono" id="cf_ntp1" placeholder="pool.ntp.org"></div>
                <div class="field"><label for="cf_ntp2">Secondary NTP</label><input class="input mono" id="cf_ntp2" placeholder="time.google.com"></div>
                <div class="field"><label for="cf_tz">POSIX timezone</label><input class="input mono" id="cf_tz" placeholder="UTC0"></div>
                <div class="field">
                  <label for="cf_pin">SIM PIN <span class="xs subtle" id="cf_pin_state"></span></label>
                  <input class="input mono" id="cf_pin" type="password" inputmode="numeric" placeholder="Leave blank to keep">
                </div>
                <div class="field" id="cf_clear_pin_wrap" hidden>
                  <label for="cf_clear_pin">Clear SIM PIN</label>
                  <label class="row" style="gap:6px;align-items:center;min-height:32px;cursor:pointer">
                    <input type="checkbox" id="cf_clear_pin">
                    <span class="sm">Clear saved SIM PIN on save</span>
                  </label>
                </div>
                <div class="field">
                  <label for="cf_rev">Board revision</label>
                  <select class="select" id="cf_rev">
                    <option value="13">v1.3 (IP5306 PMU)</option>
                    <option value="14">v1.4 (AXP192 PMU)</option>
                  </select>
                </div>
                <div class="field" id="cf_pmu_mode_wrap">
                  <label for="cf_pmu_mode">IP5306 power / battery mode</label>
                  <select class="select" id="cf_pmu_mode">
                    <option value="auto">Auto-detect battery (recommended)</option>
                    <option value="no_battery">USB Mains only (no battery, charger off)</option>
                    <option value="ups_80">Battery UPS + 80% charge cap (4.02 V, needs GPIO35 ADC)</option>
                    <option value="ups_80_cold_reset">Battery 80% cap + cold-reset on USB cut (needs GPIO35 ADC)</option>
                    <option value="ups_100">Battery UPS + 100% full charge</option>
                  </select>
                </div>
                <div class="field">
                  <label for="cf_otapass">ArduinoOTA password <span class="xs subtle" id="cf_otapass_state">(disabled)</span></label>
                  <input class="input" id="cf_otapass" type="password" minlength="8" placeholder="Min 8 chars to enable :3232 (blank = keep)">
                </div>
                <div class="field" id="cf_clear_otapass_wrap" hidden>
                  <label for="cf_clear_otapass">Disable ArduinoOTA</label>
                  <label class="row" style="gap:6px;align-items:center;min-height:32px;cursor:pointer">
                    <input type="checkbox" id="cf_clear_otapass">
                    <span class="sm">Clear OTA password (disable port 3232)</span>
                  </label>
                </div>
                <div class="field">
                  <label for="cf_webpass">Web UI password <span class="xs subtle" id="cf_webpass_state">(locked)</span></label>
                  <input class="input" id="cf_webpass" type="password" minlength="8" placeholder="User: admin, min 8 chars (blank = keep)">
                </div>
                <div class="field" id="cf_clear_webpass_wrap" hidden>
                  <label for="cf_clear_webpass">Lock / clear Web UI password</label>
                  <label class="row" style="gap:6px;align-items:center;min-height:32px;cursor:pointer">
                    <input type="checkbox" id="cf_clear_webpass">
                    <span class="sm">Clear Web UI password (re-locks LAN UI)</span>
                  </label>
                </div>
                <div class="field">
                  <label for="cf_rotate_ap_pass">Rescue AP WPA2 key <span class="xs subtle mono" id="cf_ap_pass_state"></span></label>
                  <label class="row" style="gap:6px;align-items:center;min-height:32px;cursor:pointer">
                    <input type="checkbox" id="cf_rotate_ap_pass">
                    <span class="sm">Generate new random WPA2 passphrase on save</span>
                  </label>
                </div>
              </div>
            </div>
            <div class="panel-foot">
              <button type="submit" class="btn btn-primary" id="btn_save_cfg">
                <svg class="ic" width="14" height="14"><use href="#i-save"/></svg>Save to NVS &amp; apply
              </button>
              <button type="button" class="btn" onclick="reloadConfig()">Reload from device</button>
              <span class="sm muted mono" id="cfg_msg"></span>
            </div>
          </section>
        </form>
      </div>
    </section>

    <!-- FIRMWARE: OTA updates -->
    <section class="view" id="view-firmware" hidden>
      <div class="page-body">
        <div class="stack gap-12 constrain">
          <section class="panel">
            <div class="panel-head"><span class="panel-title">Running firmware</span></div>
            <div class="panel-body">
              <dl class="kv">
                <dt>Version</dt><dd class="mono" id="fw_v">—</dd>
                <dt>Rollback state</dt><dd class="mono" id="fw_ota_state">—</dd>
                <dt>Node ID</dt><dd class="mono" id="fw_node">—</dd>
                <dt>Board / PMU</dt><dd class="mono" id="fw_board">—</dd>
                <dt>OTA security</dt><dd class="mono" id="fw_sec">—</dd>
                <dt>Free / min heap</dt><dd class="mono" id="fw_heap">—</dd>
                <dt>Uptime</dt><dd class="mono" id="fw_up">—</dd>
              </dl>
              <div id="fw_pending_actions" class="row wrap gap-6" hidden style="margin-top:10px;align-items:center">
                <button type="button" class="btn btn-sm btn-primary" data-diag onclick="runOtaAction('confirm_ota')">Keep this firmware</button>
                <button type="button" class="btn btn-sm btn-danger" id="btn_ota_rb_fw" data-diag onclick="runOtaAction('rollback_ota')">Roll back</button>
                <span class="xs muted">Note: rebooting while pending rolls back to the previous partition.</span>
              </div>
            </div>
            <div class="panel-sub stack gap-8">
              <div class="section-label"><span>Upload compiled firmware (.bin)</span><span class="mono" id="ota_pct"></span></div>
              <div class="row wrap gap-6">
                <input type="file" id="ota_file" accept=".bin" aria-label="Firmware binary file">
                <button type="button" class="btn btn-primary" data-diag onclick="uploadOtaBin()">
                  <svg class="ic" width="14" height="14"><use href="#i-upload"/></svg>Upload &amp; flash
                </button>
              </div>
              <div class="prog-track" id="ota_prog_wrap" hidden><div class="prog-fill" id="ota_prog_bar"></div></div>
            </div>
            <div class="panel-sub stack gap-8">
              <div class="section-label"><span>Pull firmware from HTTP / HTTPS URL</span></div>
              <div class="input-group">
                <input class="input mono" id="ota_url" placeholder="https://example.com/firmware/lilygo_tcall_relay.bin" aria-label="Firmware URL">
                <button type="button" class="btn" data-diag onclick="pullOtaUrl()">Pull &amp; flash</button>
              </div>
              <details class="xs muted" style="margin-top:4px">
                <summary style="cursor:pointer">Advanced recovery overrides (use only with USB access at hand)</summary>
                <div class="stack gap-6" style="margin-top:6px">
                  <label class="row" style="gap:6px;align-items:center;cursor:pointer">
                    <input type="checkbox" id="ota_allow_downgrade">
                    <span>Allow downgrade (older <code>fw_seq</code> or pre-2.9.4 image)</span>
                  </label>
                  <label class="row" style="gap:6px;align-items:center;cursor:pointer">
                    <input type="checkbox" id="ota_force_pending">
                    <span>Force while <code>PENDING_VERIFY</code> (overwrites rollback fallback slot)</span>
                  </label>
                </div>
              </details>
            </div>
            <div class="panel-foot">
              <span class="sm mono muted" id="ota_msg">Idle. Select a .bin image or enter a URL to flash OTA.</span>
            </div>
          </section>
        </div>
      </div>
    </section>
  </main>
</div>

<script>
const $ = (id) => document.getElementById(id);
const setText = (id, v) => { const el = $(id); if (el) el.textContent = v; };
const hideEl = (id) => { const el = $(id); if (el) el.hidden = true; };

const LINK_TAGS = new Set(['WSS','TLS','WIFI','DNS','HTTP','PING','TRACE']);
const MODEM_TAGS = new Set(['SIM800','MODEM','SMS','CALL','DIAG']);
const ISSUE_RE = /err|fail|timeout|disconnect|brownout|warn|reset|panic|abort|refused|unreach|invalid/i;
const AT_PRESETS = ['ATI','AT+CGMR','AT+CSQ','AT+CREG?','AT+COPS?','AT+CCID','AT+CIMI','AT+CBC','AT+CPMS?','AT+CSCA?'];
const TAB_TITLES = { overview:'Overview', logs:'Logs', console:'Console', config:'Config', firmware:'Firmware' };

const state = {
  tab: 'overview',
  status: null,
  cfgLoaded: false,
  caDirty: false,
  busy: false,
  logs: [],
  lastLogSeq: 0,
  filtered: [],
  logCat: 'all',
  selectedSeq: null,
  lastWsError: '—',
  toastTimer: null
};

function toast(msg) {
  setText('toast_txt', msg);
  $('toast').hidden = false;
  clearTimeout(state.toastTimer);
  state.toastTimer = setTimeout(() => { $('toast').hidden = true; }, 3800);
}

function setBusy(v) {
  state.busy = v;
  document.querySelectorAll('[data-diag]').forEach((b) => { b.disabled = v || b.dataset.forceDisabled === '1'; });
}

function setDot(id, tone) {
  const el = $(id);
  if (el) el.className = 'dot ' + tone;
}

function setStatusBadge(id, tone, text) {
  const el = $(id);
  if (!el) return;
  el.className = 'status ' + tone + (id === 'hdr_link' ? ' hide-mobile' : '');
  el.textContent = '';
  const d = document.createElement('span');
  d.className = 'dot';
  el.appendChild(d);
  el.appendChild(document.createTextNode(text));
}

function setNav(open) {
  $('shell').classList.toggle('nav-open', !!open);
}

function syncThemeIcon() {
  const dark = document.documentElement.getAttribute('data-theme') !== 'light';
  $('theme_ic').setAttribute('href', dark ? '#i-sun' : '#i-moon');
  const btn = $('btn_theme');
  btn.title = dark ? 'Switch to light theme' : 'Switch to dark theme';
  btn.setAttribute('aria-label', btn.title);
}

function toggleTheme() {
  const next = document.documentElement.getAttribute('data-theme') === 'light' ? 'dark' : 'light';
  document.documentElement.setAttribute('data-theme', next);
  try { localStorage.setItem('raspsms_theme', next); } catch (e) {}
  syncThemeIcon();
}

function setTab(tab, fromHash) {
  if (!TAB_TITLES[tab]) tab = 'overview';
  state.tab = tab;
  setNav(false);
  Object.keys(TAB_TITLES).forEach((k) => { $('view-' + k).hidden = (k !== tab); });
  document.querySelectorAll('.nav-item[data-tab]').forEach((b) => {
    b.classList.toggle('active', b.getAttribute('data-tab') === tab);
  });
  setText('hdr_title', TAB_TITLES[tab]);
  if (!fromHash) {
    try { history.replaceState(null, '', '#' + tab); } catch (e) {}
  }
  if (tab === 'logs') loadLogs();
  if (tab === 'config' && !state.cfgLoaded) loadStatus();
}

function refreshActive() {
  loadStatus();
  if (state.tab === 'logs') loadLogs();
}

function fmtUptime(s) {
  if (s === null || s === undefined) return '—';
  const sec = Number(s) || 0;
  const d = Math.floor(sec / 86400);
  const h = Math.floor((sec % 86400) / 3600);
  const m = Math.floor((sec % 3600) / 60);
  const r = sec % 60;
  if (d > 0) return d + 'd ' + String(h).padStart(2,'0') + 'h ' + String(m).padStart(2,'0') + 'm';
  if (h > 0) return h + 'h ' + String(m).padStart(2,'0') + 'm ' + String(r).padStart(2,'0') + 's';
  return m + 'm ' + String(r).padStart(2,'0') + 's';
}

function fmtKb(b) {
  return b ? Math.round(b / 1024) + ' KB' : '—';
}

function classifyLog(e) {
  const tag = (e.tag || '').toUpperCase();
  const isIssue = tag === 'WDT' || ISSUE_RE.test(e.msg || '');
  let cat = 'system';
  if (LINK_TAGS.has(tag)) cat = 'link';
  else if (MODEM_TAGS.has(tag)) cat = 'modem';
  let tone = 'tone-off';
  if (isIssue) tone = /err|fail|panic|abort|brownout|refused/i.test(e.msg || '') ? 'tone-err' : 'tone-warn';
  else if (cat === 'modem') tone = 'tone-ok';
  else if (cat === 'link') tone = 'tone-info';
  return { cat, isIssue, tone };
}

async function loadStatus() {
  try {
    const r = await fetch('/api/status');
    const d = await r.json();
    state.status = d;
    state.lastWsError = d.last_ws_error || '—';

    const nodeId = d.node_id || 'tcall';
    const fw = d.fw_version ? 'v' + d.fw_version : '—';
    const rev = d.board_revision || ('v1.' + (d.board_rev === 14 ? '4' : '3'));
    setText('sb_avatar', nodeId.slice(0, 2).toUpperCase());
    setText('sb_node', nodeId);
    setText('sb_fw', fw);
    setText('sb_board', rev);
    setText('hdr_sub', nodeId + ' · ' + fw + ' · ' + rev + (d.ip ? ' · ' + d.ip : ''));

    // Subsystem tones
    const cdActive = Boolean(d.modem_cooldown);
    const cdRem = Number(d.modem_cooldown_remaining_sec || 0);
    const fmtCd = (s) => Math.floor(s / 60) + 'm ' + String(s % 60).padStart(2, '0') + 's';
    const simOk = !!(d.modem_ready && d.cpin === 'READY');
    const simTone = cdActive ? 'tone-warn' : (simOk ? 'tone-ok' : 'tone-err');
    const simText = cdActive ? ('COOLDOWN ' + fmtCd(cdRem)) : (d.modem_ready ? (d.cpin || 'WAIT') : 'NO_UART');
    setDot('dot_sim', simTone);
    setText('sb_sim', simText);
    setStatusBadge('ov_sim_st', simTone, simText);
    const cdBtn = $('btn_cooldown');
    const cdLbl = $('btn_cooldown_lbl');
    if (cdBtn && cdLbl) {
      cdLbl.textContent = cdActive ? ('Resume SIM800 (' + fmtCd(cdRem) + ')') : 'Pause SIM800 (5m)';
      cdBtn.title = cdActive
        ? 'SIM800 is powered off in cool-down; click to wake and resume immediately'
        : 'Power off SIM800 for 5 minutes (full RF/SIM cool-down) then auto-resume';
    }

    const netTone = d.cell_registered ? 'tone-ok' : 'tone-warn';
    const netText = d.cell_registered ? ((d.carrier || 'REG') + ' ' + d.dbm + 'dBm') : ('CREG ' + (d.creg ?? '?'));
    setDot('dot_net', netTone);
    setText('sb_net', netText);

    const wsTone = d.ws_connected ? 'tone-ok' : (d.wifi_connected ? 'tone-warn' : 'tone-err');
    const wsText = d.ws_connected ? (d.ws_secure ? 'WSS' : 'WS') : (d.wifi_connected ? 'HTTP_FALLBACK' : 'AP_ONLY');
    setDot('dot_ws', wsTone);
    setText('sb_ws', wsText);
    setStatusBadge('ov_ws_st', wsTone, wsText);
    setStatusBadge('hdr_link', wsTone, wsText);

    const ntpTone = d.ntp_synced ? 'tone-ok' : 'tone-warn';
    setDot('dot_ntp', ntpTone);
    setText('sb_ntp', d.ntp_synced ? 'synced' : 'pending');

    const pwrSrc = d.power_source || (d.charging ? 'USB (chg)' : (d.usb_power ? 'USB' : 'Battery'));
    const pwrTone = d.usb_power ? 'tone-ok' : ((d.battery_pct ?? 0) <= 25 ? 'tone-err' : 'tone-warn');
    const pwrCompact = (d.battery_pct ?? 0) + '%' + (d.battery_mv > 0 ? ' ' + d.battery_mv + 'mV' : '');
    setDot('dot_pwr', pwrTone);
    setText('sb_pwr', pwrCompact);
    setStatusBadge('ov_pwr_st', pwrTone, pwrSrc);

    // Statusline
    setText('sl_sim', simText);
    setText('sl_csq', (d.csq ?? '—') + '/31');
    setText('sl_dbm', (d.dbm ?? '—') + ' dBm');
    setText('sl_creg', d.creg ?? '—');
    setText('sl_oper', d.carrier || '—');
    setText('sl_cpms', (d.sim_used ?? 0) + '/' + (d.sim_total ?? 0));
    setText('sl_pwr', pwrSrc + ' ' + pwrCompact);
    setText('sl_ip', d.wifi_connected ? d.ip : ('AP ' + (d.ap_ip || '192.168.4.1')));
    setText('sl_heap', fmtKb(d.free_heap));
    setText('sl_up', fmtUptime(d.uptime_s));

    // Overview KV
    setText('st_uart', cdActive ? ('PAUSED IN COOLDOWN (' + fmtCd(cdRem) + ' left)') : (d.modem_ready ? 'ONLINE (115200 8N1)' : 'NO RESPONSE'));
    setText('st_cpin', d.cpin || '—');
    setText('st_carrier', (d.carrier || 'None') + ' · CREG ' + (d.creg ?? '—') + (d.cell_registered ? ' (registered)' : ' (unregistered)'));
    setText('st_signal', 'CSQ ' + (d.csq ?? '—') + '/31 · ' + (d.dbm ?? '—') + ' dBm');
    setText('st_imsi', d.imsi || '—');
    setText('st_iccid', d.iccid || '—');
    setText('st_imei', d.imei || '—');
    setText('st_slots', (d.sim_used ?? 0) + ' / ' + (d.sim_total ?? 0) +
      ((d.sms_quarantined_count || 0) > 0 ? (' · ' + d.sms_quarantined_count + ' quarantined') : ''));

    // S6: Surface SMS forwarding configuration errors & quarantined slots prominently
    const smsAlertBanner = $('sms_alert_banner');
    if (smsAlertBanner) {
      const alertParts = [];
      if (d.sms_config_error) {
        alertParts.push('Server refuses SMS events (' + d.sms_config_error + ') — check API key & server URL.');
      }
      if ((d.sms_quarantined_count || 0) > 0) {
        let qDetail = d.sms_quarantined_count + ' SMS slot(s) quarantined (retried hourly)';
        if (Array.isArray(d.sms_quarantined_slots) && d.sms_quarantined_slots.length > 0) {
          qDetail += ': ' + d.sms_quarantined_slots.map((s) => '#' + s.index + (s.http_code ? ' (HTTP ' + s.http_code + ')' : '')).join(', ');
        }
        alertParts.push(qDetail);
      }
      if (alertParts.length > 0) {
        setText('sms_alert_txt', alertParts.join(' | '));
        smsAlertBanner.hidden = false;
      } else {
        smsAlertBanner.hidden = true;
      }
    }

    setText('st_pmu', rev + ' · ' + (d.pmu_type || 'Unknown'));
    setText('st_pwr_src', pwrSrc + (d.battery_full ? ' (full)' : ''));
    const batParts = [(d.battery_pct ?? 0) + '%'];
    if (d.battery_mv > 0) batParts.push(d.battery_mv + ' mV');
    if (d.battery_ma) batParts.push((d.battery_ma > 0 ? '+' : '') + d.battery_ma + ' mA');
    setText('st_bat', batParts.join(' · '));
    setText('st_vbus', d.vbus_mv > 0 ? d.vbus_mv + ' mV' : '—');
    const vbatEl = $('st_vbat');
    vbatEl.textContent = '';
    if (d.sim_vbat_mv > 0) {
      vbatEl.appendChild(document.createTextNode(d.sim_vbat_mv + ' mV '));
      const tg = document.createElement('span');
      const low = d.sim_vbat_mv < 3550;
      tg.className = 'tag mono ' + (low ? 'tone-err' : 'tone-ok');
      tg.textContent = low ? 'LOW <3550 mV' : 'OK';
      vbatEl.appendChild(tg);
    } else {
      vbatEl.textContent = '—';
    }
    setText('st_pwr_urc', d.last_power_urc || 'None');
    setText('st_host', d.hostname || '—');
    setText('st_mac', d.mac_address || '—');
    const apParts = [d.ap_ip || '—'];
    if (d.ap_ssid) apParts.push(d.ap_ssid);
    if (d.ap_pass) apParts.push('WPA2: ' + d.ap_pass);
    setText('st_ap', apParts.join(' · '));

    setText('st_wifi', d.wifi_connected ? ((d.wifi_ssid || 'Wi-Fi') + ' · ' + d.wifi_rssi + ' dBm') : 'Not connected');
    setText('st_ip', d.wifi_connected ? (d.ip || '—') : '—');
    setText('st_ipv6', !d.ipv6_enabled ? 'Disabled (IPv4 only)' : (d.wifi_connected ? (d.ipv6_global || d.ipv6_link_local || 'Pending SLAAC') : '—'));
    setText('st_gw', d.wifi_connected ? ((d.gateway_ip || '—') + ' / ' + (d.subnet_mask || '—')) : '—');
    setText('st_dns', d.wifi_connected ? [d.dns1 || d.dns_ip, d.dns2].filter(Boolean).join(', ') || '—' : '—');
    setText('st_ws_url', (d.ws_url || '—') + (d.ws_remote_ip ? (' [' + d.ws_remote_ip + ']') : '') + ' (' + (d.ws_connect_count ?? 0) + ' conn)');
    setText('st_tls', (d.tls_insecure ? 'INSECURE' : 'STRICT_CA') + ' · ' + (d.builtin_ca_count || 5) + ' built-in' + (d.has_custom_ca ? ' + custom' : ''));
    setText('st_ws_err', d.last_ws_error || 'None');
    setText('st_time', (d.time_local || '—') + (d.ntp_synced ? ' · NTP synced' : ' · NTP pending'));

    setText('wd_boot', d.boot_reason || '—');
    setText('wd_streak', (d.at_fail_streak ?? 0) + ' / 5 before hard-reset');
    setText('wd_resets', (d.hard_resets ?? 0) + ' hard · ' + (d.cell_resets ?? 0) + ' cell · ' + (d.offline_reboots ?? 0) + ' offline');
    setText('wd_event', d.last_wdt_event || 'None');
    setText('wd_up', fmtUptime(d.uptime_s) + ' (' + (d.uptime_s ?? 0) + 's)');
    setText('wd_heap', fmtKb(d.free_heap) + ' / ' + fmtKb(d.min_free_heap) + ' / ' + fmtKb(d.max_alloc_heap) +
      (d.stack_hwm_bytes != null ? (' · stack ' + d.stack_hwm_bytes + ' B') : ''));
    setText('wd_nvs', (d.nvs_used_entries != null && d.nvs_available_entries != null)
      ? (d.nvs_used_entries + ' used · ' + d.nvs_available_entries + ' available')
      : '—');
    setText('wd_boot_ms', (d.boot_http_ready_ms ?? '—') + ' / ' + (d.boot_ntp_sync_ms ?? '—') + ' / ' + (d.boot_ws_ready_ms ?? '—') + ' ms');
    setText('wd_perf', (d.loop_last_ms ?? 0) + '/' + (d.loop_max_ms ?? 0) + ' ms · hb ' + (d.last_heartbeat_ms ?? 0) + ' ms · ws ' + (d.last_ws_connect_ms ?? 0) + ' ms');

    // Firmware tab summary & W3 OTA rollback state
    const fwSeqText = (d.fw_seq != null) ? (' (seq ' + d.fw_seq + ')') : '';
    setText('fw_v', fw + fwSeqText);
    const otaPending = Boolean(d.ota_pending_verify);
    const rbPossible = d.ota_rollback_possible !== false;
    const otaStEl = $('fw_ota_state');
    if (otaStEl) {
      otaStEl.textContent = '';
      const tg = document.createElement('span');
      tg.className = 'tag mono ' + (otaPending ? 'tone-warn' : 'tone-ok');
      tg.textContent = otaPending
        ? (rbPossible ? 'PENDING VERIFY (rollback armed)' : 'PENDING VERIFY (no fallback slot)')
        : 'Confirmed valid';
      otaStEl.appendChild(tg);
    }
    const otaBanner = $('ota_pending_banner');
    if (otaBanner) {
      otaBanner.hidden = !otaPending;
      if (otaPending) {
        setText('ota_pending_txt',
          'OTA pending verification' + fwSeqText + ': ' +
          (rbPossible
            ? 'automatic rollback is armed. Rebooting now will roll back to the previous firmware.'
            : 'no valid previous OTA partition exists for rollback.'));
      }
    }
    const fwPendAct = $('fw_pending_actions');
    if (fwPendAct) fwPendAct.hidden = !otaPending;
    ['btn_ota_rb_banner', 'btn_ota_rb_fw'].forEach((id) => {
      const b = $(id);
      if (b) {
        b.dataset.forceDisabled = rbPossible ? '' : '1';
        b.disabled = state.busy || !rbPossible;
      }
    });
    const rbLbl = $('btn_reboot_lbl');
    if (rbLbl) rbLbl.textContent = (otaPending && rbPossible) ? 'Reboot (rolls back)' : 'Reboot';
    const rbBtn = $('btn_reboot_esp');
    if (rbBtn) {
      rbBtn.title = (otaPending && rbPossible)
        ? 'Firmware is PENDING_VERIFY: rebooting now rolls back to the previous firmware partition'
        : 'Reboot ESP32';
    }
    setText('fw_node', nodeId);
    setText('fw_board', rev + ' · ' + (d.pmu_type || 'Unknown'));
    const pmuModeWrap = $('cf_pmu_mode_wrap');
    if (pmuModeWrap) pmuModeWrap.hidden = !String(d.pmu_type || '').startsWith('IP5306 (v1.3)');
    setText('fw_sec', (d.signed_ota_enforced ? 'ECDSA-P256 Signed OTA ENFORCED' : 'Unsigned OTA allowed') +
      ' · ArduinoOTA ' + (d.arduino_ota_enabled ? 'active (:3232)' : 'disabled'));
    setText('fw_heap', fmtKb(d.free_heap) + ' / ' + fmtKb(d.min_free_heap));
    setText('fw_up', fmtUptime(d.uptime_s));

    const webAuthOn = Boolean(d.web_auth_enabled || d.has_web_pass);
    const setupLocked = Boolean(d.web_setup_required) || !webAuthOn;
    const setupBanner = $('setup_lock_banner');
    if (setupBanner) setupBanner.hidden = !setupLocked;
    setText('cf_webpass_state', webAuthOn ? '(Basic Auth: admin)' : '(LOCKED — set min 8 chars)');
    const clrWrap = $('cf_clear_webpass_wrap');
    if (clrWrap) clrWrap.hidden = !webAuthOn;
    const hasOtaPass = Boolean(d.has_ota_pass);
    setText('cf_otapass_state', d.arduino_ota_enabled ? '(active :3232)' : (hasOtaPass ? '(saved)' : '(disabled)'));
    const clrOtaWrap = $('cf_clear_otapass_wrap');
    if (clrOtaWrap) clrOtaWrap.hidden = !hasOtaPass;
    setText('cf_ap_pass_state', d.ap_pass ? '(' + d.ap_pass + ')' : '(set Web UI password to view)');
    const hasApiKey = Boolean(d.has_api_key);
    setText('cf_key_state', hasApiKey ? '(saved)' : '(none)');
    const clrKeyWrap = $('cf_clear_key_wrap');
    if (clrKeyWrap) clrKeyWrap.hidden = !hasApiKey;
    const hasSimPin = Boolean(d.has_sim_pin);
    setText('cf_pin_state', hasSimPin ? '(saved)' : '(none)');
    const clrPinWrap = $('cf_clear_pin_wrap');
    if (clrPinWrap) clrPinWrap.hidden = !hasSimPin;
    const hasCustomCa = Boolean(d.has_custom_ca);
    setText('cf_ca_state', hasCustomCa ? ('(saved: ' + (d.custom_ca_len || 0) + ' B)') : '(none)');
    const clrCaWrap = $('cf_clear_ca_wrap');
    if (clrCaWrap) clrCaWrap.hidden = !hasCustomCa;

    if (!state.cfgLoaded && !setupLocked) {
      state.cfgLoaded = true;
      state.caDirty = false;
      $('cf_ssid').value = d.wifi_ssid || '';
      $('cf_static_ip').value = d.cfg_static_ip || '';
      $('cf_gateway').value = d.cfg_gateway || '';
      $('cf_subnet').value = d.cfg_subnet || '';
      $('cf_dns1').value = d.cfg_dns1 || '';
      $('cf_dns2').value = d.cfg_dns2 || '';
      $('cf_ipv6').value = d.ipv6_enabled === false ? '0' : '1';
      $('cf_ws').value = d.ws_url || '';
      $('cf_http').value = d.http_base || '';
      $('cf_node').value = d.node_id || 'tcall-1';
      $('cf_tls').value = d.tls_insecure ? '1' : '0';
      $('cf_ntp1').value = d.ntp_server_1 || 'pool.ntp.org';
      $('cf_ntp2').value = d.ntp_server_2 || '';
      $('cf_tz').value = d.ntp_tz || 'UTC0';
      $('cf_rev').value = String(d.board_rev || 13);
      if ($('cf_pmu_mode')) $('cf_pmu_mode').value = d.pmu_mode || 'auto';
      if (webAuthOn) {
        try {
          const caRes = await fetch('/api/ca');
          if (caRes.ok) {
            const caData = await caRes.json();
            $('cf_ca').value = caData.custom_ca || '';
            state.caDirty = false;
          }
        } catch (e) {}
      }
    }
  } catch (e) {}
}

function parseReportFallback(report) {
  const out = [];
  const lines = String(report || '').split('\n');
  for (let i = 0; i < lines.length; i++) {
    const m = lines[i].match(/^#(\d+)\s+\[([^\]]+)\]\s+\[([^\]]+)\]\s*(.*)$/);
    if (m) out.push({ seq: Number(m[1]), time: m[2].trim(), tag: m[3].trim(), msg: m[4] });
  }
  return out;
}

async function initFirstRunPassword() {
  const inp = $('setup_webpass');
  const btn = $('btn_setup_pass');
  const msg = $('setup_pass_msg');
  const pw = (inp && inp.value || '').trim();
  if (pw.length < 8) {
    if (msg) msg.textContent = 'Minimum 8 characters required.';
    return;
  }
  if (btn) btn.disabled = true;
  if (msg) msg.textContent = 'Saving admin password...';
  try {
    const r = await fetch('/api/config', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ web_pass: pw })
    });
    const d = await r.json();
    if (!r.ok || d.ok === false) {
      throw new Error(d.message || ('HTTP ' + r.status));
    }
    if (inp) inp.value = '';
    if (msg) msg.textContent = d.message || 'Saved! Reloading...';
    toast('Admin password set — sign in as admin');
    setTimeout(() => location.reload(), 900);
  } catch (e) {
    if (msg) msg.textContent = 'Failed: ' + e.message;
    toast('Failed to set admin password');
  } finally {
    if (btn) btn.disabled = false;
  }
}

async function loadLogs() {
  try {
    let url = '/api/logs';
    if (state.lastLogSeq > 0) {
      url += '?since=' + state.lastLogSeq + (state.bootId ? ('&boot_id=' + state.bootId) : '');
    }
    const r = await fetch(url);
    if (r.status === 403) {
      state.logs = [];
      state.lastLogSeq = 0;
      state.bootId = 0;
      setText('nav_log_count', '0');
      const tb = $('log_tbody');
      if (tb) {
        tb.textContent = '';
        const tr = document.createElement('tr');
        const td = document.createElement('td');
        td.colSpan = 4;
        td.className = 'empty';
        td.textContent = 'First-run lock: set a Web UI admin password above to view device logs.';
        tr.appendChild(td);
        tb.appendChild(tr);
      }
      return;
    }
    if (!r.ok) return;
    const d = await r.json();
    state.lastWsError = d.last_ws_error || state.lastWsError;
    const bootChanged = Boolean(d.boot_id && state.bootId && d.boot_id !== state.bootId);
    if (d.boot_id) state.bootId = d.boot_id;
    const raw = Array.isArray(d.entries) ? d.entries : parseReportFallback(d.report);
    if (d.incremental && !d.reset && !bootChanged && state.lastLogSeq > 0) {
      if (raw.length > 0) {
        const merged = raw.slice().reverse().concat(state.logs);
        const seen = new Set();
        state.logs = merged.filter((e) => {
          if (seen.has(e.seq)) return false;
          seen.add(e.seq);
          return true;
        }).slice(0, 60);
      }
    } else {
      state.logs = raw.slice().reverse();
    }
    if (state.logs.length > 0) {
      state.lastLogSeq = state.logs[0].seq;
    } else if (typeof d.last_seq === 'number') {
      state.lastLogSeq = d.last_seq;
    }
    setText('nav_log_count', String(state.logs.length));
    populateTagSelect();
    renderLogs();
  } catch (e) {}
}

function populateTagSelect() {
  const sel = $('log_tag');
  const cur = sel.value;
  const tags = Array.from(new Set(state.logs.map((e) => (e.tag || '').trim()).filter(Boolean))).sort();
  sel.textContent = '';
  const optAll = document.createElement('option');
  optAll.value = '';
  optAll.textContent = 'All tags';
  sel.appendChild(optAll);
  tags.forEach((t) => {
    const o = document.createElement('option');
    o.value = t;
    o.textContent = t;
    sel.appendChild(o);
  });
  if (tags.includes(cur)) sel.value = cur;
}

function setLogCat(cat) {
  state.logCat = cat;
  document.querySelectorAll('#log_seg .seg-item').forEach((b) => {
    b.classList.toggle('active', b.getAttribute('data-cat') === cat);
  });
  renderLogs();
}

function onLogFilter() {
  $('log_q_clr').hidden = !$('log_q').value;
  renderLogs();
}

function clearLogQuery() {
  $('log_q').value = '';
  $('log_q_clr').hidden = true;
  renderLogs();
}

function renderLogs() {
  const q = $('log_q').value.trim().toLowerCase();
  const tagFilter = $('log_tag').value;
  const counts = { all: 0, link: 0, modem: 0, system: 0, issues: 0 };
  const base = [];

  for (let i = 0; i < state.logs.length; i++) {
    const e = state.logs[i];
    if (tagFilter && e.tag !== tagFilter) continue;
    if (q) {
      const hay = (String(e.seq) + ' ' + (e.time || '') + ' ' + (e.tag || '') + ' ' + (e.msg || '')).toLowerCase();
      if (hay.indexOf(q) < 0) continue;
    }
    const meta = classifyLog(e);
    counts.all++;
    counts[meta.cat]++;
    if (meta.isIssue) counts.issues++;
    base.push({ e, meta });
  }

  Object.keys(counts).forEach((k) => setText('lc_' + k, String(counts[k])));

  state.filtered = base.filter((x) => {
    if (state.logCat === 'all') return true;
    if (state.logCat === 'issues') return x.meta.isIssue;
    return x.meta.cat === state.logCat;
  });

  const tb = $('log_tbody');
  tb.textContent = '';
  if (state.filtered.length === 0) {
    const tr = document.createElement('tr');
    const td = document.createElement('td');
    td.colSpan = 4;
    td.className = 'empty';
    td.textContent = state.logs.length ? 'No events match the current filters.' : 'Event ring buffer is empty.';
    tr.appendChild(td);
    tb.appendChild(tr);
  } else {
    state.filtered.forEach((item) => {
      const e = item.e;
      const tr = document.createElement('tr');
      tr.className = 'clickable' + (state.selectedSeq === e.seq ? ' is-selected' : '');
      tr.onclick = () => selectLog(e.seq);

      const tdSeq = document.createElement('td');
      tdSeq.className = 'mono subtle nowrap';
      tdSeq.textContent = '#' + String(e.seq).padStart(3, '0');

      const tdTime = document.createElement('td');
      tdTime.className = 'mono subtle nowrap';
      tdTime.textContent = e.time || '—';

      const tdTag = document.createElement('td');
      tdTag.className = 'nowrap';
      const st = document.createElement('span');
      st.className = 'status ' + item.meta.tone;
      const dot = document.createElement('span');
      dot.className = 'dot';
      st.appendChild(dot);
      st.appendChild(document.createTextNode(e.tag || 'LOG'));
      tdTag.appendChild(st);

      const tdMsg = document.createElement('td');
      tdMsg.className = 'col-msg';
      const div = document.createElement('div');
      div.className = 'truncate';
      div.textContent = e.msg || '';
      tdMsg.appendChild(div);

      tr.append(tdSeq, tdTime, tdTag, tdMsg);
      tb.appendChild(tr);
    });
  }
  renderDrawer();
}

function selectLog(seq) {
  state.selectedSeq = (state.selectedSeq === seq) ? null : seq;
  renderLogs();
}

function closeDrawer() {
  if (state.selectedSeq === null) return;
  state.selectedSeq = null;
  renderLogs();
}

function stepLog(delta) {
  const list = state.filtered;
  if (!list.length) return false;
  const idx = list.findIndex((x) => x.e.seq === state.selectedSeq);
  const next = idx === -1 ? (delta > 0 ? 0 : list.length - 1) : idx + delta;
  if (next < 0 || next >= list.length || next === idx) return false;
  state.selectedSeq = list[next].e.seq;
  renderLogs();
  const row = document.querySelector('#log_tbody tr.is-selected');
  if (row && row.scrollIntoView) row.scrollIntoView({ block: 'nearest' });
  return true;
}

function renderDrawer() {
  const drawer = $('log_drawer');
  const item = state.filtered.find((x) => x.e.seq === state.selectedSeq);
  if (!item) {
    drawer.hidden = true;
    return;
  }
  const e = item.e;
  const idx = state.filtered.indexOf(item);
  drawer.hidden = false;
  $('dr_prev').disabled = idx <= 0;
  $('dr_next').disabled = idx >= state.filtered.length - 1;

  const seqStr = '#' + String(e.seq).padStart(3, '0');
  setText('dr_seq', seqStr);
  setStatusBadge('dr_status', item.meta.tone, e.tag || 'LOG');
  setText('dr_cat', item.meta.cat);
  setText('dr_k_seq', String(e.seq));
  setText('dr_k_time', e.time || '—');
  setText('dr_k_tag', e.tag || '—');
  setText('dr_k_sev', item.meta.isIssue ? (item.meta.tone === 'tone-err' ? 'error' : 'warning') : 'info');
  setText('dr_k_node', (state.status && state.status.node_id) || '—');
  setText('dr_k_ws', state.lastWsError || '—');
  setText('dr_msg', e.msg || '');
  setText('dr_raw', seqStr + ' [' + (e.time || '') + '] [' + String(e.tag || '').padEnd(5, ' ') + '] ' + (e.msg || ''));
}

async function clearLogs() {
  setBusy(true);
  try {
    await fetch('/api/diag', {
      method: 'POST', headers: {'Content-Type':'application/json'}, body: JSON.stringify({ action: 'clear_logs' })
    });
    state.selectedSeq = null;
    state.lastLogSeq = 0;
    state.logs = [];
    await loadLogs();
    toast('Event log buffer cleared');
  } catch (e) {
    toast('Failed to clear logs');
  } finally {
    setBusy(false);
  }
}

async function copyById(id, label) {
  const txt = ($(id) && $(id).textContent) || '';
  if (!txt) return;
  try {
    await navigator.clipboard.writeText(txt);
    toast('Copied ' + label);
  } catch (e) {
    toast('Clipboard unavailable');
  }
}

async function scanWifi() {
  const btn = $('btn_scan');
  const box = $('wifi_aps');
  btn.disabled = true;
  box.hidden = false;
  box.textContent = 'Scanning 2.4 GHz networks...';
  try {
    const r = await fetch('/api/wifi_scan');
    const list = await r.json();
    box.textContent = '';
    if (!Array.isArray(list) || !list.length) {
      box.textContent = 'No access points found.';
      return;
    }
    list.forEach((ap) => {
      const b = document.createElement('button');
      b.type = 'button';
      b.className = 'btn btn-sm';
      const s = document.createElement('span');
      s.textContent = ap.ssid || '(hidden)';
      const rssi = document.createElement('span');
      rssi.className = 'mono xs subtle';
      rssi.textContent = ap.rssi + ' dBm';
      b.append(s, rssi);
      b.onclick = () => { $('cf_ssid').value = ap.ssid || ''; toast('Selected SSID ' + (ap.ssid || '')); };
      box.appendChild(b);
    });
  } catch (e) {
    box.textContent = 'Wi-Fi scan failed.';
  } finally {
    btn.disabled = false;
  }
}

function reloadConfig() {
  state.cfgLoaded = false;
  loadStatus().then(() => toast('Reloaded config from device'));
}

async function saveConfig() {
  const msg = $('cfg_msg');
  const btn = $('btn_save_cfg');
  const newWebPass = $('cf_webpass').value.trim();
  const clearWebPass = Boolean($('cf_clear_webpass') && $('cf_clear_webpass').checked);
  if (!clearWebPass && newWebPass.length > 0 && newWebPass.length < 8) {
    msg.textContent = 'Save failed: Web UI password must be at least 8 characters.';
    toast('Web UI password must be at least 8 characters');
    return;
  }
  const newOtaPass = $('cf_otapass').value.trim();
  const clearOtaPass = Boolean($('cf_clear_otapass') && $('cf_clear_otapass').checked);
  if (!clearOtaPass && newOtaPass.length > 0 && newOtaPass.length < 8) {
    msg.textContent = 'Save failed: ArduinoOTA password must be at least 8 characters.';
    toast('ArduinoOTA password must be at least 8 characters');
    return;
  }
  btn.disabled = true;
  msg.textContent = 'Saving to NVS...';
  const body = {
    wifi_ssid: $('cf_ssid').value,
    wifi_pass: $('cf_pass').value,
    clear_wifi_pass: Boolean($('cf_clear_wifi_pass') && $('cf_clear_wifi_pass').checked),
    static_ip: $('cf_static_ip').value.trim(),
    gateway: $('cf_gateway').value.trim(),
    subnet: $('cf_subnet').value.trim(),
    dns1: $('cf_dns1').value.trim(),
    dns2: $('cf_dns2').value.trim(),
    ipv6_enabled: $('cf_ipv6').value === '1',
    ws_url: $('cf_ws').value.trim(),
    http_base: $('cf_http').value.trim(),
    node_id: $('cf_node').value.trim(),
    tls_insecure: $('cf_tls').value === '1',
    clear_custom_ca: Boolean($('cf_clear_ca') && $('cf_clear_ca').checked),
    clear_sim_pin: Boolean($('cf_clear_pin') && $('cf_clear_pin').checked),
    api_key: $('cf_key').value.trim(),
    clear_api_key: Boolean($('cf_clear_key') && $('cf_clear_key').checked),
    ota_pass: newOtaPass,
    clear_ota_pass: clearOtaPass,
    web_pass: newWebPass,
    clear_web_pass: clearWebPass,
    rotate_ap_pass: Boolean($('cf_rotate_ap_pass') && $('cf_rotate_ap_pass').checked),
    ntp_server_1: $('cf_ntp1').value.trim(),
    ntp_server_2: $('cf_ntp2').value.trim(),
    ntp_tz: $('cf_tz').value.trim(),
    board_rev: parseInt($('cf_rev').value, 10),
    pmu_mode: $('cf_pmu_mode') ? $('cf_pmu_mode').value : 'auto'
  };
  const newSimPin = $('cf_pin').value.trim();
  if (newSimPin) body.sim_pin = newSimPin;
  if (state.caDirty) {
    const caVal = $('cf_ca').value.trim();
    if (caVal) body.custom_ca = caVal;
  }
  try {
    const r = await fetch('/api/config', {
      method: 'POST', headers: {'Content-Type':'application/json'}, body: JSON.stringify(body)
    });
    const d = await r.json();
    if (!r.ok || d.ok === false) {
      throw new Error(d.message || ('HTTP ' + r.status));
    }
    msg.textContent = d.message || 'Saved';
    toast(d.message || 'Configuration saved to NVS');
    $('cf_pin').value = '';
    if ($('cf_clear_pin')) $('cf_clear_pin').checked = false;
    $('cf_pass').value = '';
    if ($('cf_clear_wifi_pass')) $('cf_clear_wifi_pass').checked = false;
    $('cf_key').value = '';
    $('cf_key').disabled = false;
    if ($('cf_clear_key')) $('cf_clear_key').checked = false;
    $('cf_otapass').value = '';
    if ($('cf_clear_otapass')) $('cf_clear_otapass').checked = false;
    $('cf_webpass').value = '';
    if ($('cf_clear_webpass')) $('cf_clear_webpass').checked = false;
    if ($('cf_rotate_ap_pass')) $('cf_rotate_ap_pass').checked = false;
    if ($('cf_clear_ca')) $('cf_clear_ca').checked = false;
    state.caDirty = false;
    if (d.password_initialized) {
      setTimeout(() => location.reload(), 900);
      return;
    }
    setTimeout(loadStatus, 2500);
  } catch (e) {
    msg.textContent = 'Save failed: ' + e;
    toast('Failed to save config');
  } finally {
    btn.disabled = false;
  }
}

function uploadOtaBin() {
  const f = $('ota_file').files[0];
  const msg = $('ota_msg');
  if (!f) { msg.textContent = 'Select a compiled .bin file first.'; return; }
  const wrap = $('ota_prog_wrap');
  const bar = $('ota_prog_bar');
  wrap.hidden = false;
  bar.style.width = '0%';
  setText('ota_pct', '0%');
  msg.textContent = 'Uploading firmware to ESP32 flash...';
  setBusy(true);

  const fd = new FormData();
  fd.append('update', f, f.name);
  const xhr = new XMLHttpRequest();
  xhr.open('POST', '/api/ota/upload', true);
  xhr.setRequestHeader('X-OTA-Size', String(f.size));
  if ($('ota_allow_downgrade') && $('ota_allow_downgrade').checked) {
    xhr.setRequestHeader('X-OTA-Allow-Downgrade', '1');
  }
  if ($('ota_force_pending') && $('ota_force_pending').checked) {
    xhr.setRequestHeader('X-OTA-Force-Pending', '1');
  }
  xhr.upload.onprogress = (e) => {
    if (e.lengthComputable) {
      const pct = Math.round((e.loaded / e.total) * 100);
      bar.style.width = pct + '%';
      setText('ota_pct', pct + '% · ' + Math.round(e.loaded / 1024) + ' KB');
      msg.textContent = 'Flashing OTA: ' + pct + '% (' + Math.round(e.loaded / 1024) + ' / ' + Math.round(e.total / 1024) + ' KB)';
    }
  };
  xhr.onload = () => {
    setBusy(false);
    if ($('ota_allow_downgrade')) $('ota_allow_downgrade').checked = false;
    if ($('ota_force_pending')) $('ota_force_pending').checked = false;
    const ok = xhr.status === 200;
    msg.textContent = ok ? 'OTA complete. Rebooting ESP32...' : ('OTA failed: ' + xhr.responseText);
    toast(ok ? 'OTA complete, rebooting' : 'OTA upload failed');
    if (ok) setTimeout(() => location.reload(), 6000);
  };
  xhr.onerror = () => {
    setBusy(false);
    if ($('ota_allow_downgrade')) $('ota_allow_downgrade').checked = false;
    if ($('ota_force_pending')) $('ota_force_pending').checked = false;
    msg.textContent = 'Upload connection closed (device may be rebooting).';
  };
  xhr.send(fd);
}

async function pullOtaUrl() {
  const url = $('ota_url').value.trim();
  const msg = $('ota_msg');
  if (!url) { msg.textContent = 'Enter an http:// or https:// .bin URL.'; return; }
  setBusy(true);
  msg.textContent = 'Downloading and flashing firmware from URL...';
  try {
    const payload = { url };
    if ($('ota_allow_downgrade') && $('ota_allow_downgrade').checked) payload.allow_downgrade = true;
    if ($('ota_force_pending') && $('ota_force_pending').checked) payload.force = true;
    const r = await fetch('/api/ota/pull', {
      method: 'POST', headers: {'Content-Type':'application/json'}, body: JSON.stringify(payload)
    });
    const d = await r.json();
    msg.textContent = d.message || JSON.stringify(d);
    toast(d.ok ? 'OTA updated, rebooting' : 'OTA pull failed');
  } catch (e) {
    msg.textContent = 'Device rebooting into new firmware...';
  } finally {
    if ($('ota_allow_downgrade')) $('ota_allow_downgrade').checked = false;
    if ($('ota_force_pending')) $('ota_force_pending').checked = false;
    setBusy(false);
  }
}

async function runOtaAction(action) {
  if (action === 'rollback_ota' && !confirm('Roll back to the previous firmware partition and reboot now?')) {
    return;
  }
  const msg = $('ota_msg');
  setBusy(true);
  try {
    const r = await fetch('/api/diag', {
      method: 'POST',
      headers: {'Content-Type': 'application/json'},
      body: JSON.stringify({ action })
    });
    const d = await r.json();
    const rep = d.report || JSON.stringify(d);
    if (msg) msg.textContent = rep;
    toast(rep);
    if (action === 'rollback_ota' && r.ok) {
      setTimeout(() => location.reload(), 6000);
      return;
    }
    loadStatus();
  } catch (e) {
    if (msg) msg.textContent = action === 'rollback_ota' ? 'Rolling back and rebooting...' : ('OTA action failed: ' + e);
    toast(action === 'rollback_ota' ? 'Rolling back and rebooting' : 'OTA action failed');
  } finally {
    setBusy(false);
  }
}

async function runNetDiag(action) {
  const out = $('net_out');
  const target = $('net_target').value.trim();
  setBusy(true);
  out.textContent = 'Running ' + action + (target ? ' on ' + target : '') + '...';
  try {
    const r = await fetch('/api/diag', {
      method: 'POST', headers: {'Content-Type':'application/json'}, body: JSON.stringify({ action, target })
    });
    const d = await r.json();
    out.textContent = d.report || JSON.stringify(d, null, 2);
    loadStatus();
  } catch (e) {
    out.textContent = 'Network diagnostic error: ' + e;
  } finally {
    setBusy(false);
  }
}

async function toggleModemCooldown() {
  const active = Boolean(state.status && state.status.modem_cooldown);
  await runDiag(active ? 'modem_resume' : 'modem_cooldown', true);
}

async function runDiag(action, fromOverview) {
  const out = $('diag_out');
  setBusy(true);
  out.textContent = 'Running ' + action + '...';
  const body = {
    action,
    cmd: $('diag_input').value.trim(),
    recipient: $('sms_to').value.trim(),
    text: $('sms_txt').value
  };
  if (action === 'modem_cooldown') body.duration_sec = 300;
  try {
    const r = await fetch('/api/diag', {
      method: 'POST', headers: {'Content-Type':'application/json'}, body: JSON.stringify(body)
    });
    const d = await r.json();
    const rep = d.report || JSON.stringify(d, null, 2);
    out.textContent = rep;
    if (fromOverview) {
      const firstLine = rep.split('\n')[0] || action + ' complete';
      setText('ov_banner_txt', action + ': ' + firstLine);
      $('ov_banner').hidden = false;
      toast(action + ' complete');
    }
    loadStatus();
  } catch (e) {
    out.textContent = 'Request finished or device rebooting: ' + e;
    if (fromOverview) toast(action === 'reboot_esp' ? 'ESP32 rebooting' : 'Action finished');
  } finally {
    setBusy(false);
  }
}

// Init presets, keyboard shortcuts, hash routing and polling
(function init() {
  syncThemeIcon();
  const wrap = $('at_presets');
  AT_PRESETS.forEach((cmd) => {
    const b = document.createElement('button');
    b.type = 'button';
    b.className = 'btn btn-sm mono';
    b.setAttribute('data-diag', '');
    b.textContent = cmd;
    b.onclick = () => { $('diag_input').value = cmd; runDiag('at'); };
    wrap.appendChild(b);
  });

  $('diag_input').addEventListener('keydown', (ev) => {
    if (ev.key === 'Enter') { ev.preventDefault(); runDiag('at'); }
  });

  document.addEventListener('keydown', (ev) => {
    if (ev.key === 'Escape') {
      if ($('shell').classList.contains('nav-open')) { setNav(false); ev.preventDefault(); return; }
      if (state.tab === 'logs' && state.selectedSeq !== null) { closeDrawer(); ev.preventDefault(); return; }
      return;
    }
    const t = ev.target && ev.target.tagName;
    if (t === 'INPUT' || t === 'TEXTAREA' || t === 'SELECT' || (ev.target && ev.target.isContentEditable)) return;
    if (ev.ctrlKey || ev.metaKey || ev.altKey) return;
    if (state.tab === 'logs') {
      if (ev.key === 'ArrowDown' || ev.key === 'j') { if (stepLog(1)) ev.preventDefault(); }
      else if (ev.key === 'ArrowUp' || ev.key === 'k') { if (stepLog(-1)) ev.preventDefault(); }
    }
  });

  const initial = (location.hash || '').replace('#', '');
  setTab(TAB_TITLES[initial] ? initial : 'overview', true);
  loadStatus();
  loadLogs();

  setInterval(() => {
    if (document.visibilityState !== 'visible' || state.busy) return;
    loadStatus();
    if (state.tab === 'logs' && $('log_auto').checked) loadLogs();
  }, 5000);

  document.addEventListener('visibilitychange', () => {
    if (document.visibilityState === 'visible' && !state.busy) refreshActive();
  });
})();
</script>
</body>
</html>
)rawliteral";
