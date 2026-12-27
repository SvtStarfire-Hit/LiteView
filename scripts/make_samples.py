from PIL import Image, ImageDraw
import os
out = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "samples")
W,H = 640,400
frames=[]
for i in range(12):
    im = Image.new("RGBA",(W,H),(20,26,36,255))
    d = ImageDraw.Draw(im)
    for y in range(H):
        d.line([(0,y),(W,y)], fill=(20+int(40*y/H), 26+int(70*y/H), 36+int(100*y/H), 255))
    d.rectangle([W-140, 20, W-20, 140], fill=(0,0,0,0))
    cx = 80 + i*38
    d.ellipse([cx, 140, cx+120, 260], fill=(255, 170, 60, 255))
    d.ellipse([cx+30, 175, cx+90, 225], fill=(20,26,36,255))
    d.text((30, 30), f"LiteView test frame {i+1}", fill=(240,244,250,255))
    frames.append(im)
frames[0].save(os.path.join(out,"anim.webp"), save_all=True, append_images=frames[1:], duration=[120,80]*6, loop=0, quality=80, method=4)
frames[0].save(os.path.join(out,"anim.gif"), save_all=True, append_images=frames[1:], duration=[120,80]*6, loop=0, disposal=2)
frames[0].save(os.path.join(out,"still.webp"), lossless=True)
frames[0].save(os.path.join(out,"still.png"))
frames[0].convert("RGB").save(os.path.join(out,"still.jpg"), quality=90)
Image.new("RGB",(1,1),(255,0,0)).save(os.path.join(out,"one.png"))
im2 = Image.new("RGB",(500,2400),(30,40,50))
d = ImageDraw.Draw(im2)
for y in range(0,2400,100):
    d.rectangle([0,y,500,y+60], fill=(y%255, 80, 160))
im2.save(os.path.join(out,"tall.jpg"), quality=85)
print("samples written")
