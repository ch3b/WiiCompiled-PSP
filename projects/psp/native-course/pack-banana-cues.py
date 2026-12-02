"""Extract the original Banana cue sequences, instruments, and mono DSP samples."""

import argparse
import hashlib
import json
import mmap
from pathlib import Path
import struct
import wave


def extract(archive, output):
    def u32(data, offset):
        return struct.unpack_from(">I",data,offset)[0]

    def sound_items(data):
        assert data[:6]==b"RSAR\xfe\xff"
        symbols=u32(data,16)+8
        info=u32(data,24)+8
        strings=symbols+u32(data,symbols)
        tables=[info+u32(data,info+8*i+4) for i in range(5)]

        def row(table,index):
            assert index<u32(data,table)
            return info+u32(data,table+8+8*index)

        def name(index):
            start=symbols+u32(data,strings+4+4*index)
            return data[start:data.find(b"\0",start)].decode("ascii")

        def file_data(file_id):
            entry=row(tables[3],file_id)
            members=info+u32(data,entry+24)
            membership=row(members,0)
            group=row(tables[4],u32(data,membership))
            items=info+u32(data,group+36)
            location=row(items,u32(data,membership+4))
            assert u32(data,location)==file_id
            header=u32(data,group+16)+u32(data,location+4)
            waves=u32(data,group+24)+u32(data,location+12)
            return header,waves

        for sound_id in (256,257):
            sound=row(tables[0],sound_id)
            label=name(u32(data,sound))
            sequence=info+u32(data,sound+28)
            entry_offset,bank_id=struct.unpack_from(">2I",data,sequence)
            head,_=file_data(u32(data,sound+4))
            assert data[head:head+4]==b"RSEQ"
            seq_data=head+u32(data,head+16)
            sequence_at=seq_data+u32(data,seq_data+8)+entry_offset
            # The two authored sequences use Program, a note, and End.
            # Fly also sets an envelope and portamento control before its note.
            expected = {
                256: ("SE_ITM_BANANA_FLY", bytes.fromhex("8119d064d132d246d36ec9533c7f50ff")),
                257: ("SE_ITM_BANANA_GND", bytes.fromhex("81043e7f00ff")),
            }
            expected_name, expected_commands = expected[sound_id]
            commands=data[sequence_at:sequence_at+len(expected_commands)]
            if label != expected_name or commands != expected_commands:
                raise ValueError(f"unexpected authored sequence for sound {sound_id}")
            program=commands[1]
            bank_file=u32(data,row(tables[1],bank_id)+4)
            bank,waves=file_data(bank_file)
            assert data[bank:bank+4]==b"RBNK" and data[waves:waves+4]==b"RWAR"
            bank_table=bank+u32(data,bank+16)+8
            instrument=bank_table+u32(data,bank_table+8+program*8)
            sample=u32(data,instrument)
            wave_table=waves+u32(data,waves+16)+8
            sample_ref=wave_table+4+sample*12
            size=u32(data,sample_ref+8)
            wave_start=waves+u32(data,waves+24)+u32(data,sample_ref+4)
            metadata=dict(sound_id=sound_id,name=label,entry_offset=entry_offset,
                          bank=bank_id,program=program,sample=sample,sequence=commands.hex(),
                          instrument=data[instrument:instrument+48].hex(),wave_offset=wave_start,
                          wave_bytes=size)
            yield metadata,data[wave_start:wave_start+size]

    cues=[]
    with archive.open("rb") as source, mmap.mmap(source.fileno(),0,access=mmap.ACCESS_READ) as data:
        for cue,rwav in sound_items(data):
            assert rwav[:6]==b"RWAV\xfe\xff"
            info=u32(rwav,16)+8
            body=u32(rwav,24)+8
            codec,looped,channels,rate_high,rate_low=struct.unpack_from(">4BH",rwav,info)
            assert codec==2 and channels==1 and rwav[body-8:body-4]==b"DATA"
            loop_begin,nibble_end=struct.unpack_from(">2I",rwav,info+8)
            channel_list=info+u32(rwav,info+16)
            channel=info+u32(rwav,channel_list)
            coefficients=info+u32(rwav,channel+4)
            samples=decode(rwav[body+u32(rwav,channel):],rwav[coefficients:],nibble_end)
            rate=(rate_high<<16)|rate_low
            cue.update(sample_rate=rate,sample_count=len(samples)//2,looped=bool(looped),
                       loop_start=(loop_begin//16)*14+max(0,loop_begin%16-2),
                       rwav_sha256=hashlib.sha256(rwav).hexdigest())
            output.joinpath(cue["name"]+".rwav").write_bytes(rwav)
            with wave.open(str(output / (cue["name"]+".wav")),"wb") as result:
                result.setparams((1,2,rate,0,"NONE","not compressed"))
                result.writeframes(samples)
            cues.append(cue)
    return cues


def decode(audio, parameters, nibble_end):
    coefficients=struct.unpack_from(">16h",parameters)
    recent,older=struct.unpack_from(">2h",parameters,36)
    pcm=bytearray()
    for frame in range((nibble_end+15)//16):
        predictor,shift=audio[8*frame]>>4,audio[8*frame]&15
        low,high=coefficients[2*predictor:2*predictor+2]
        for sample in range(2,min(16,nibble_end-frame*16)):
            packed=audio[8*frame+sample//2]
            value=packed&15 if sample&1 else packed>>4
            signed=value-16 if value>=8 else value
            result=max(-32768,min(32767,((signed<<shift)*2048+low*recent+high*older+1024)>>11))
            older,recent=recent,result
            pcm.extend(struct.pack("<h",result))
    return bytes(pcm)


if __name__ == "__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive",type=Path)
    parser.add_argument("output",type=Path)
    args=parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    manifest = extract(args.archive, args.output)
    (args.output / "banana-cues.json").write_text(json.dumps(manifest, indent=2) + "\n",
                                                 encoding="utf-8")
