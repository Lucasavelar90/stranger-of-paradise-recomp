"""NGS2 output paths observed on the S25. Keep the regular mixer as fallback."""
def patch_routes(s,swap):
    s=swap(s,'    case 0x30000002u: { /* Mastering LFE */',r'''    case 0x20000005u: { /* Submixer peak meter */
        if(fx_enabled() && v->rack_id==NGS2_RACK_SUBMIXER && sz>=16){
            v->fx.meter=fx_uint(body)==1;
            v->fx.peak=0.f;
        }
        break;
    }
    case 0x30000001u: { /* Mastering matrix, explicit 8 x 8 */
        if(!is_mastering_rack(v->rack_id)||!fx_enabled()) break;
        v->fx.routing=0;
        if(sz<24||v->bus_ch!=8||fx_uint(body)!=15||fx_uint(body+4)!=64)break;
        uintptr_t addr=0;memcpy(&addr,body+8,sizeof(addr));
        int ok=fx_read_points(v->fx.matrix,addr,sizeof(v->fx.matrix)),identity=1;
        unsigned nonzero=0;
        for(unsigned k=0;ok&&k<64;k++){
            float gain=v->fx.matrix[k];
            if(!isfinite(gain)||fabsf(gain)>4.f){ok=0;break;}
            if(gain!=(k%9==0?1.f:0.f))identity=0;
            nonzero+=gain!=0.f;
        }
        if(ok&&!identity)v->fx.routing=1;
        static unsigned reports;
        if(reports<4){
            reports++;
            fprintf(stderr,"SOP NGS master 8x8 mode=%s active_levels=%u\n",
                !ok?"fallback":identity?"identity":nonzero?"matrix":"mute",nonzero);
        }
        break;
    }
    case 0x30000002u: { /* Mastering LFE */''')
    s=swap(s,'        if (is_sampler_rack(v->rack_id) && size >= sizeof(Ngs2SamplerState)) {','''        if(v->rack_id==NGS2_RACK_SUBMIXER && size>=12 && v->fx.meter && v->playing){
            memcpy((uint8_t*)state+8,&v->fx.peak,sizeof(float));
        }
        if (is_sampler_rack(v->rack_id) && size >= sizeof(Ngs2SamplerState)) {''')
    s=swap(s,'        fx_bus(&v->fx,g_bus_bufs[v->bus_buf_idx],grain,v->bus_ch);','''        fx_bus(&v->fx,g_bus_bufs[v->bus_buf_idx],grain,v->bus_ch);
        if(v->fx.meter){
            float h=0.f;
            for(unsigned j=0;j<grain*v->bus_ch;j++){
                float x=fabsf(g_bus_bufs[v->bus_buf_idx][j]);
                if(x>h)h=x;
            }
            v->fx.peak=h;
        }''')
    s=swap(s,'            mix_channels(g_bus_bufs[v->bus_buf_idx], v->bus_ch, mix_out, out_ch, grain, 1.0f);','''            const float *in=g_bus_bufs[v->bus_buf_idx];
            if(v->fx.routing && out_ch==8 && v->bus_ch==8){
                /* Same destination-major layout as voice port matrices.
                   Multiple masters may feed this output. Always accumulate. */
                for(unsigned oc=0;oc<8;oc++)for(unsigned ic=0;ic<8;ic++){
                    float w=v->fx.matrix[8*oc+ic];
                    if(w==0.f)continue;
                    for(unsigned f=0;f<grain;f++)mix_out[8*f+oc]+=in[8*f+ic]*w;
                }
            }else mix_channels(in, v->bus_ch, mix_out, out_ch, grain, 1.0f);''')
    s=swap(s,'        convert_output(mix_out, info[bi].buffer, info[bi].wf_type, ns);','''        size_t cap=info[bi].size/wf_sample_bytes(info[bi].wf_type);
        if(cap<ns)ns=cap-cap%out_ch;
        convert_output(mix_out, info[bi].buffer, info[bi].wf_type, ns);''')
    s=swap(s,'    int order[NGS2_MAX_BUS_BUFS * 2];','    int order[NGS2_MAX_VOICES];')
    # StopImmediately still clears the queue. For a normal Stop, retain an
    # owned copy of a short, non-streaming PCM buffer until release finishes.
    key='static int short_enabled(void){'
    s=swap(s,key,r'''static int retain_for_release(Ngs2Voice *v){
    Ngs2BlockNode *b=v->blk_head;
    if(!b)return 0;
    if(b->is_at9||b->decoded_pcm||b->raw_copy)return 1;
    if(!v->is_short||b->next||!b->raw_data||!v->frame_bytes||v->fmt.num_ch!=1)return 0;
    size_t n=(size_t)b->num_frames*v->frame_bytes;
    if(!n||n>192*1024)return 0;
    uint8_t *owned=malloc(n);
    if(!fx_snapshot(owned,(uintptr_t)b->raw_data,n)){free(owned);return 0;}
    b->raw_data=b->raw_copy=owned;
    return 1;
}
'''+key)
    s=swap(s,'(v->blk_head->is_at9||v->blk_head->decoded_pcm) && fx_release(&v->fx.env))break;',
        '''fx_release(&v->fx.env) && retain_for_release(v))break;
            v->fx.env.release=0;''')
    s=swap(s,'''                free(blk->decoded_pcm);
                free(blk);''','''                free(blk->decoded_pcm);
                free(blk->raw_copy);
                free(blk);''')
    # The render lock already serializes all systems. Do not add pressure
    # to the guest stack, or allocate on audio callback.
    s=swap(s,'    float tmp_out[NGS2_MAX_GRAIN * NGS2_MAX_CH];','    static float tmp_out[NGS2_MAX_GRAIN * NGS2_MAX_CH];')
    s=swap(s,'    float mix_out[NGS2_MAX_GRAIN * NGS2_MAX_CH];','    float *mix_out=tmp_out; /* All sampler sends completed. */')
    return s
