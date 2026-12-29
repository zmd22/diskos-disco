#!/usr/bin/env python3
"""Real LVGL navigation plus an independent check of every settings page's rows, order and size.

ORDER is the agreed hierarchy (docs/SETTINGS_TEMPLATE.md), written out here on purpose instead of read from the
production table. A theme or firmware may leave rows out; it may not reorder them or add others."""
from pathlib import Path
import json,os,subprocess,tempfile
from artdec_test import png
ui=Path(__file__).resolve().parents[1]
roots=['Display','Playback','Audio','Library','Connectivity','Battery & power','System']
THEME={6:'Stone',8:'Ring',9:'Braun',10:'Disco',11:'Null',12:'Squash',13:'Zune',15:'Graphite',16:'Dunkel',17:'Tide',18:'Blink',19:'Peek'}
DARK_ONLY=[8,11,16,17,18,19]
MENU=[8,10,11,12,16,17,18,19]                    # themes with an editable main menu and hints
ORDER={
 'Display':['Brightness','Outdoor mode','Light / dark','Text & layout','Lyrics & Immersive','Screensaver & lock','Menus & gestures','Accent colour','*','Theme'],
 'Text & layout':['Text size','Screen transitions','List motion','Screen rotation'],
 'Lyrics & Immersive':['Progressive lyrics','Estimate word timing','Immersive lyrics','Circular control','Control action','Immersive style'],
 'Screensaver & lock':['Screensaver delay','Screensaver style','Lock Screen','Clock Accent','Screensaver GIF','Clock on GIF','Lock on timeout','Screen-off delay'],
 'Menus & gestures':['Menu items','Quick Settings items','Quick Settings style','Quick Settings layout','Shortcuts','Navigation side','Menu timeout','Gestures','Back-swipe distance'],
 'Gestures':['Main icon','Main icon double-tap','Main icon hold','Menu double tap','Menu hold','Title hold','Back-swipe distance'],
 'Theme settings':['Colours','Main screen','Music screen','Controls','Waves','Moving strips','Daylight','Blinking','Cover in the eyes','Layout','Backlight','Spectrum bars','Accent colour','Now Playing style','Show on screen'],
 'Colours':['Accent colour','Progress colour','Volume colours','Equalizer colours','Rim sheen','Colour scheme','Menu colours'],
 'Music screen':['Controls','Background','Track font','Text alignment','Progress shape','Show on screen'],
 'Show on screen':['Clock','Weather','Track times','Track number','Album','Playback state','Playback mode'],
 'Playback':['Play Mode','Resume Playback','Play Through Folders','Up Next','SongSphere','Sleep timer'],
 'Sleep timer':['Duration','When Sleep Ends'],
 'Audio':['Equalizer','Max Volume','Gain','Balance','ReplayGain','Gapless','DAC Filter','DRE','DSD Output','SPDIF Output','Working Mode'],
 'Library':['Rescan Library','Rescan When Charging','Import Playlists','Smart Playlists','Hide Duplicates','Artists','Library seek','Album track numbers','Artwork cache','Album View'],
 'Connectivity':['Wi-Fi','Sendspin','MPD Remote Control','Online services','Quiet Wi-Fi for Bluetooth','aptX (experimental)','Bluetooth Codec','Shared BT Volume','Bluetooth'],
 'Sendspin':['Sendspin','Server','Player Name','Sync Delay','Pair with a Code','Pairing Token','Allow Unpaired','Forget Servers'],
 'Online services':['Online album art','Online lyrics','Auto-tag','Weather'],
 'Smart Playlists':['Use (experimental)','Sound Scan','Only When Charging','Scan Speed','Listen To','Playlist Length','Follow Recent Songs'],
 'Battery & power':['Battery details','Battery percentage','Charging Limit','Charging','Idle Power-off','Restart','Shut down'],
 'Charging':['Charging Limit','Skip Limit Once','Charging Speed','Heat Limit'],
 'System':['Update Disco','Update from SD Card','Language','Date & Time','Volume Keys','Default UI','Help','How to','Debug Mode','Reset Disco Settings','About'],
 'Help':['How to','Interaction hints','Show hints again'],
 'Date & Time':['Automatic Time','Time Zone','Set Date & Time','24-Hour Time'],
 'Volume Keys':['Press','Double Press','Long Press'],
 'About':['Version','Temperature','Device Info'],
}
OPTIONAL={'Theme settings','Gestures','Colours','Music screen','Show on screen','Help','Charging'}
all_cases=[]
with tempfile.TemporaryDirectory(prefix='settings-alignment-') as tmp:
 p=Path(tmp);art=p/'art.png';art.write_bytes(png(64,64,(110,50,160)))
 for theme,name in THEME.items():
  for variant in ([0] if theme in DARK_ONLY else [0,1]):
   (ui/'tests/host_build/diskos.conf').unlink(missing_ok=True)
   r=subprocess.run([str(ui/'tests/host_build/host-render'),str(theme),str(variant),'preview-home','0',str(p/'out.ppm')],env={**os.environ,'REVIEW_SETTINGS_ALIGNMENT':'1','ZNP_PATH':str(art),'CFG_INT':'disco_hints=2'},capture_output=True,text=True,timeout=60)
   assert r.returncode==0,(theme,variant,r.stdout[-2000:],r.stderr[-2500:])
   assert 'SETTINGS_UNPLACED' not in r.stdout,[x for x in r.stdout.splitlines() if 'UNPLACED' in x]
   actual_roots=[x.split('|')[2] for x in r.stdout.splitlines() if x.startswith('SETTINGS_ROOT|')]
   assert actual_roots==roots,(theme,actual_roots)
   pages={}
   for line in r.stdout.splitlines():
    if not line.startswith('SETTINGS_ROW|'):continue
    _,page,label,toggle,key,kind=line.split('|');pages.setdefault(page,[]).append({'label':label,'toggle':int(toggle),'key':key,'kind':int(kind)})
   assert set(ORDER)-OPTIONAL<=set(pages)<=set(ORDER),(theme,set(pages)^set(ORDER))
   for page,items in pages.items():
    labels=[x['label'] for x in items]
    want=[name+' settings' if x=='*' else x for x in ORDER[page]]
    assert len(labels)==len(set(labels)),(theme,page,'duplicate',labels)
    assert labels==[x for x in want if x in labels],(theme,page,labels,want)
    assert len(labels)>1,(theme,page,'only one row',labels)
   has=lambda page,label:label in [x['label'] for x in pages.get(page,[])]
   assert has('Display','Light / dark')==(theme not in DARK_ONLY),theme
   assert has('Display','Outdoor mode')==(theme!=13),(theme,'Outdoor mode must be there to turn off')
   assert has('Playback','Up Next')==(theme in [6,15]),theme
   assert ('Help' in pages)==(theme in MENU)!=has('System','How to'),theme
   assert has('Screensaver & lock','Screensaver style'),theme
   all_cases.append({'theme':theme,'variant':variant,'roots':actual_roots,'pages':pages})
   print(f'PASS theme {theme}/{variant}: common roots, {sum(map(len,pages.values()))} settings rows, ordering and real navigation',flush=True)
# Optional export supports the review document without changing production settings.
if os.environ.get('SETTINGS_MANIFEST_OUT'):Path(os.environ['SETTINGS_MANIFEST_OUT']).write_text(json.dumps(all_cases,indent=2)+'\n')
print(f'PASS settings alignment across all {len(THEME)} themes / {len(all_cases)} appearances')
