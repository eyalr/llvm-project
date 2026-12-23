let checks = 0;
const p = new DataView(new ArrayBuffer(2));
for (let a=0; a<256; ++a) for (let b=0; b<256; ++b) {
  p.setUint8(0,a);
  p.setUint8(1,b);
  for (const little of [false,true]) {
    const hi=little ? b : a, lo=little ? a : b;
    for (const v of [(hi<<8)+lo,(hi<<8)|lo,(hi<<8)^lo]) {
      if (v!==p.getUint16(0,little)) throw Error("mismatch");
      ++checks;
    }
  }
}
console.log(checks);
