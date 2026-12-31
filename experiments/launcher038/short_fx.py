"""Optional level control and one-shot audio counters in the generated sampler."""
def patch_short(s,swap):
    s=swap(s,'    VoiceFx fx;', '''    VoiceFx fx;
    int is_short;
    float detail_gain;
    unsigned detail_hold;''')
    s=swap(s,'static uint64_t g_blocks_decoded = 0;',r'''static uint64_t g_blocks_decoded = 0;
typedef struct {
    unsigned queued,decoded,silent,unrouted,muted,boosted,decoder_errors;
    float source_peak,mix_peak;
} ShortStats;
static ShortStats sfx;
static int short_enabled(void){
    static int state;
    if(!state){const char *s=getenv("SOP_SHORT_FX");state=(s&&*s=='1')?2:1;}
    return state==2;
}
static void short_mix(Ngs2Voice *v,float *buf,unsigned grain,float peak,unsigned rate){
    /* Compare silence, missing destinations and a muted mono matrix separately.
       No waveform, pointer, sample ID or voice data is written to the log. */
    if(peak<=1.e-7f){sfx.silent++;return;}
    sfx.decoded++;if(peak>sfx.source_peak)sfx.source_peak=peak;
    int linked=0;float weight=0.f;
    for(int i=0;i<NGS2_MAX_PORTS;i++){
        Ngs2Port *p=&v->ports[i];int d=p->dest_vi;
        if(d<0||d>=g_voice_hi)continue;
        Ngs2Voice *bus=&g_voices[d];
        if(!bus->used||bus->handle!=p->dest_handle||!bus->setup||!bus->playing||bus->bus_buf_idx<0)continue;
        linked=1;
        if(!isfinite(p->volume)||p->volume==0)continue;
        int m=p->matrix_id;
        float level=1.f;
        if(m>=0&&m<NGS2_MAX_MATRICES&&v->matrices[m].num_levels==bus->bus_ch){
            level=0.f;
            for(unsigned c=0;c<bus->bus_ch;c++)
                level=fmaxf(level,fabsf(v->matrices[m].levels[c]));
        }
        /* Upper bound across sends. Leave panning and relative gains intact. */
        weight+=fabsf(p->volume)*level;
    }
    int open=weight>0.f;
    if(!linked)sfx.unrouted++;else if(!open)sfx.muted++;
    if(!short_enabled()||!open)return;
    /* One-shot detail. A loud hit in the middle of a grain should not
       drop the gain instantly at the start of that grain. Ramp into the
       hit, then hold for 45 ms to avoid pumping up the decay. */
    if(!grain || !rate || !isfinite(peak) || !isfinite(weight))return;
    float target=fx_clamp(.0625f/fmaxf(peak*weight,1.e-8f),1.f,2.f);
    float prev=v->detail_gain;
    if(prev<1.f)prev=target;
    float gain=target;
    unsigned ramp=grain;
    if(target<=prev){
        if(target<2.f)v->detail_hold=rate*45u/1000u;
        if(prev>target){
            /* A short bounded look-ahead, using only the current grain. */
            unsigned n=rate/500u;
            if(n>grain)n=grain;
            ramp=1;
            while(ramp<n && fabsf(buf[ramp-1])*weight*prev<.09f)ramp++;
        }
    }else{
        unsigned hold=v->detail_hold;
        v->detail_hold=hold>grain?hold-grain:0;
        float elapsed=grain>hold?(float)(grain-hold):0.f;
        gain=prev+(target-prev)*(elapsed/(.12f*rate+elapsed));
    }
    v->detail_gain=gain;
    if(gain>1.0001f||prev>1.0001f){
        sfx.boosted++;
        float step=(gain-prev)/(float)ramp;
        for(unsigned j=0;j<grain;j++)
            buf[j]*=j<ramp?prev+step*(j+1):gain;
    }
}''')
    s=swap(s,'    v->waveform_data = NULL;','''    v->waveform_data = NULL;
    v->is_short=0;v->detail_gain=0;v->detail_hold=0;''')
    s=swap(s,'    v->waveform_data = data;','''    v->waveform_data = data;
    v->is_short=0;v->detail_gain=0;v->detail_hold=0;
    if(!(flags&1u) && num_blocks==1 && v->fmt.num_ch==1 && !blocks[0].num_repeats){
        uint64_t frames=blocks[0].num_samples;
        if(!frames||frames==UINT32_MAX){
            if(v->at9_handle&&v->at9_superframe_size>0){
                frames=((uint64_t)blocks[0].data_size+v->at9_superframe_size-1)/v->at9_superframe_size;
                frames*=v->at9_frames_in_sf*v->at9_frame_samples;
            }else if (v->fmt.wf_type==NGS2_WF_VAG||v->fmt.wf_type==NGS2_WF_HEVAG)
                frames=blocks[0].data_size/16*28;
            else if(v->frame_bytes)frames=blocks[0].data_size/v->frame_bytes;
        }
        v->is_short=frames>0&&frames<=v->fmt.sample_rate;
        if(v->is_short)sfx.queued++;
    }''')
    s=swap(s,'        if (st != 0 || used <= 0 || blk->byte_off + (uint32_t)used > blk->data_size) {','''        if (st != 0 || used <= 0 || blk->byte_off + (uint32_t)used > blk->data_size) {
            if(v->is_short)sfx.decoder_errors++;''')
    s=swap(s,'        if(fx_enabled()){\n            float peak=0.f;', '''        if(fx_enabled()||v->is_short){
            float peak=0.f;''')
    s=swap(s,'            v->fx.peak=peak;','''            v->fx.peak=peak;
            if(v->is_short)short_mix(v,tmp_out,grain,peak,sys_rate);''')
    s=swap(s,'    rcount++;',r'''    rcount++;
    if(peak>sfx.mix_peak)sfx.mix_peak=peak;
    if(rcount%500==0){
        if(sfx.queued||sfx.decoded||sfx.silent||sfx.decoder_errors)
            fprintf(stderr,"SOP short fx grain=%llu queued=%u audible_grains=%u silent=%u no_bus=%u muted=%u decode_err=%u boosted=%u peak=%.6f mix=%.6f\n",
                (unsigned long long)rcount,sfx.queued,sfx.decoded,sfx.silent,sfx.unrouted,sfx.muted,
                sfx.decoder_errors,sfx.boosted,sfx.source_peak,sfx.mix_peak);
        memset(&sfx,0,sizeof(sfx));
    }''')
    return s
