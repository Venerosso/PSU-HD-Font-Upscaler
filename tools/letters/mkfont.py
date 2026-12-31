from fontTools.ttLib import TTFont
from fontTools import subset
J=set(range(0x21,0x7f))|set(range(0xa1,0x180))|set(range(0x2010,0x2600))|set(range(0x2600,0x2700))|set(range(0x3000,0x3100))|set(range(0xff01,0xffa0))
for a in range(1,95):
    for b in range(1,95):
        try:J.add(ord(bytes([a+0xa0,b+0xa0]).decode('euc_jp')))
        except:pass
for a in range(0x81,0xfd):           # Windows-31J extras
    for b in range(0x40,0xfd):
        try:
            c=bytes([a,b]).decode('cp932');J.add(ord(c)) if len(c)==1 else 0
        except:pass
J={c for c in J if not 0xe000<=c<0xf900}
have=set()
for src,name,out in(('full/SawarabiGothic-Regular.ttf','PSUHD Letters A','a.ttf'),('full/BIZUDGothic-Regular.ttf','PSUHD Letters B','b.ttf')):
    f=TTFont(src);want=(J&set(f.getBestCmap()))-have;have|=want
    o=subset.Options();o.hinting=False;o.layout_features=[];o.glyph_names=False;o.name_IDs=['*'];o.notdef_outline=True;o.drop_tables+=['GSUB','GPOS','GDEF','DSIG','VORG','vhea','vmtx','BASE','gasp','meta','STAT','kern'];s=subset.Subsetter(o);s.populate(unicodes=want);s.subset(f)
    for r in list(f['name'].names):
        if r.nameID in(1,3,4,6,16):f['name'].setName(name if r.nameID!=6 else name.replace(' ',''),r.nameID,r.platformID,r.platEncID,r.langID)
    f.save('../../src/'+out);print(out,len(want),f['head'].unitsPerEm,'left',len(J-have))
