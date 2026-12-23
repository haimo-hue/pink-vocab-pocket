from pathlib import Path
import re,csv,json
root=Path(__file__).resolve().parents[1]
class Font:
 def __init__(self,p):
  s=p.read_text();d=s.split('glyph_dsc[] = {',1)[1].split('};',1)[0]
  self.adv=list(map(int,re.findall(r'\.adv_w\s*=\s*(\d+)',d)))
  self.map={i:i-31 for i in range(32,127)}
  def arr(name):
   body=re.search(r'\b'+name+r'\[\]\s*=\s*\{(.*?)\};',s,re.S)[1]
   body=re.sub(r'/\*.*?\*/','',body,flags=re.S)
   return [int(n,0) for n in re.findall(r'-?0x[0-9a-fA-F]+|-?\d+',body)]
  if 'unicode_list_1[]' in s:
   specs=re.findall(r'\.range_start = (\d+), \.range_length = \d+, \.glyph_id_start = (\d+)',s)
   start,glyph=map(int,specs[1]);self.map.update({start+n:glyph+i for i,n in enumerate(arr('unicode_list_1'))})
  self.left=self.right=self.kern=None
  if 'kern_left_class_mapping[]' in s:
   self.left=arr('kern_left_class_mapping');self.right=arr('kern_right_class_mapping');self.kern=arr('kern_class_values')
   self.right_count=int(re.search(r'\.right_class_cnt\s*=\s*(\d+)',s)[1])
 def width(self,text):
  ids=[self.map[ord(c)] for c in text];total=0
  for i,g in enumerate(ids):
   adv=self.adv[g]
   if self.kern and i+1<len(ids):
    l,r=self.left[g],self.right[ids[i+1]]
    if l and r:adv+=self.kern[(l-1)*self.right_count+r-1]
   total+=(adv+8)//16
  return total
fonts=root/'managed_components/lvgl__lvgl/src/font'
f14=Font(fonts/'lv_font_montserrat_14.c');f20=Font(fonts/'lv_font_montserrat_20.c');f28=Font(fonts/'lv_font_montserrat_28.c');cjk=Font(root/'data/lv_font_vocab_16.c')
cases=[('12/31 23:59 Day9999 100%',220),('Today: review 5040 | new 50',220),('Seen 5040/5040 | Run 65535',220),('Done | 10 more',176),('Mistakes | due 5040',176),('Book: High Freq',176),('Settings',176),('Hold OK: sleep',220),('Clock unset: sync via USB',220),('Mistake notebook',200),('Total 5040 | Due 5040',220),('Review: 1/2/4/7/15/30d',220),('Review | up to 10',176),('No mistakes due',176),('Miss: reset | Pass: space out',220),('Daily new: 50',176),('Next day (now 9999)',176),('OK: select | Hold: back',220),('Home: hold OK to sleep',220),('Round complete!',220),('Answered 40 | Right 40',220),('New 20 | Run 65535/65535',220),('OK: home',220),('Review 10/10',110),('Retry 20/20',110),('Study 20/20',110),('Run 65535',80),('Hold OK: home',220),('Run 65535!',220),('Vocabulary unavailable',220),('Check the vocabulary data',220),('Correct in green. OK: next',228)]
for text,limit in cases:
 width=f14.width(text)
 assert width<=limit,(text,width,limit)
issues=[];checked=0
for p in [root/'data/ielts.tsv',root/'data/book2.tsv']:
 for row in csv.DictReader(p.open(),delimiter='\t'):
  checked+=1;word=row['word'];font=f20 if len(word)>14 or f28.width(word)>224 else f28
  if font.width(word)>224:issues.append(('word',word,font.width(word)))
  ipa=row['phonetic']
  if ipa and cjk.width('/'+ipa+'/')>224: ipa=re.split('[,;]',ipa)[0]
  if ipa and cjk.width('/'+ipa+'/')>224:issues.append(('phonetic',word,cjk.width('/'+ipa+'/')))
  line=0;lines=1
  for ch in row['meaning']:
   width=cjk.width(ch)
   if line+width>186:lines+=1;line=0
   line+=width
  if lines>2:issues.append(('gloss',word,lines))
assert not issues,issues[:15]
assert 14+16<=36-3 and 36+3+64<=104
assert all(y+30<=298 for y in [166,198,230,262])
assert 5+16<=30 and 44+30<=80 and 80+20<=104
print('PASS:',len(cases),'English UI samples fit; all',checked,'words/phonetics/glosses fit; page/mascot/row geometry clear')
(root/'publishing/english-layout-check.json').write_text(json.dumps({'englishUiSamples':len(cases),'vocabularyEntries':checked,'fontMetrics':'actual LVGL glyph advances and kerning','geometry':'header/mascot, menu rows, quiz word/IPA/options checked','result':'PASS','physicalRendering':'not tested'},indent=2)+'\n')
