"""Genera los grafos ONNX SIN pesos: los pesos se leen del .ckpt original por offset."""
import torch, yaml, sys, os, zipfile, hashlib, struct, numpy as np, onnx
from onnx import numpy_helper
from ml_collections import ConfigDict
from einops import rearrange, pack, unpack
from audio_separator.separator.uvr_lib_v5.tfc_tdf_v3 import TFC_TDF_net
from audio_separator.separator.uvr_lib_v5.roformer.bs_roformer import BSRoformer
M='/tmp/claude-0/as/run/modelos/'
torch.set_num_threads(2)

def load_yaml(p): return yaml.load(open(p),Loader=yaml.FullLoader)

class Core(torch.nn.Module):   # espectro -> máscaras; STFT y producto complejo van en C++
    def __init__(s,m): super().__init__(); s.m=m
    def forward(s,spec):       # (1, 2050, T, 2)
        m=s.m
        x=m.band_split(rearrange(spec,"b f t c -> b t (f c)"))
        for tt,ft in m.layers:
            x=x.permute(0,2,1,3); B,F,T,D=x.shape
            x=tt(x.reshape(B*F,T,D)).reshape(B,F,T,D)
            x=x.permute(0,2,1,3)
            x=ft(x.reshape(B*T,F,D)).reshape(B,T,F,D)
        x=m.final_norm(x)
        def est(e):
            outs=[]
            for i,mlp in enumerate(e.to_freqs):
                h=mlp[0](x[:,:,i,:]); n=h.shape[2]//2
                outs.append(h[:,:,:n]*torch.sigmoid(h[:,:,n:]))
            return torch.cat(outs,dim=2)
        mask=torch.stack([est(e) for e in m.mask_estimators],dim=1)
        return rearrange(mask,"b n t (f c) -> b n f t c",c=2)

def externalize(path, ckpt, out):
    z=zipfile.ZipFile(ckpt); raw=open(ckpt,'rb'); where={}
    for i in z.infolist():
        if '/data/' not in i.filename: continue
        assert i.compress_type==0
        raw.seek(i.header_offset); h=raw.read(30); n,e=struct.unpack('<HH',h[26:30])
        off=i.header_offset+30+n+e; raw.seek(off)
        where[hashlib.sha1(raw.read(i.file_size)).hexdigest()]=(off,i.file_size)
    g=onnx.load(path); missing=0
    for t in g.graph.initializer:
        a=numpy_helper.to_array(t); b=a.tobytes()
        if len(b)<4096: continue
        hit=where.get(hashlib.sha1(b).hexdigest())
        if hit is None: missing+=len(b); continue
        t.ClearField('raw_data'); t.ClearField('float_data'); t.data_location=onnx.TensorProto.EXTERNAL
        del t.external_data[:]
        for k,v in (('location',os.path.basename(ckpt)),('offset',hit[0]),('length',hit[1])):
            e=t.external_data.add(); e.key=k; e.value=str(v)
    del g.graph.value_info[:]
    open(out,'wb').write(g.SerializeToString())
    print(out,'grafo MB',round(os.path.getsize(out)/1e6,1),'pesos embebidos que no están en el ckpt MB',round(missing/1e6,2))

def export(net, example, name, ckpt, dyn=None):
    with torch.no_grad():
        torch.onnx.export(net,example,name+'.full.onnx',input_names=['in'],output_names=['out'],opset_version=23,dynamo=True,optimize=False,external_data=True)
    externalize(name+'.full.onnx', M+ckpt, name+'.onnx')

which=sys.argv[1]
if which=='drumsep':
    cfg=ConfigDict(load_yaml(M+'config_drumsep_mdx23c.yaml'))
    net=TFC_TDF_net(cfg,device='cpu'); net.load_state_dict(torch.load(M+'MDX23C-DrumSep-aufr33-jarredou.ckpt',map_location='cpu',weights_only=True)); net.eval()
    class Id:
        def __call__(s,x): return x
        def inverse(s,x): return x
    net.stft=Id()
    export(net, torch.randn(1,4,1024,256), 'drumsep', 'MDX23C-DrumSep-aufr33-jarredou.ckpt')
else:
    c=load_yaml(M+'BS-Roformer-SW.yaml'); kw=dict(c['model']); kw['flash_attn']=True
    for k in ('freqs_per_bands','multi_stft_resolutions_window_sizes'): kw[k]=tuple(kw[k])
    kw.pop('dim_freqs_in',None)
    net=BSRoformer(**kw)
    sd=torch.load(M+'BS-Roformer-SW.ckpt',map_location='cpu',weights_only=True); net.load_state_dict(sd); net.eval()
    chunk=352800; T=chunk//512+1; print('chunk',chunk,'T',T,'instrumentos',c['training']['instruments'])
    export(Core(net), torch.randn(1,2050,T,2)*0.1, 'main', 'BS-Roformer-SW.ckpt')
