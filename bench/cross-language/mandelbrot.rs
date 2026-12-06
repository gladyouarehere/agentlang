// Port of Are We Fast Yet's Mandelbrot kernel.
#[unsafe(no_mangle)]
pub extern "C" fn awfy_kernel(size: u32) -> u64 {
    let mut sum = 0u64;
    let mut byte_acc = 0u32;
    let mut bit_num = 0u32;
    let mut y = 0;

    while y < size {
        let ci = 2.0 * f64::from(y) / f64::from(size) - 1.0;
        let mut x = 0;

        while x < size {
            let mut zrzr = 0.0;
            let mut zi = 0.0;
            let mut zizi = 0.0;
            let cr = 2.0 * f64::from(x) / f64::from(size) - 1.5;
            let mut z = 0u32;
            let mut not_done = true;
            let mut escape = 0;

            while not_done && z < 50 {
                let zr = zrzr - zizi + cr;
                zi = 2.0 * zr * zi + ci;
                zrzr = zr * zr;
                zizi = zi * zi;

                if zrzr + zizi > 4.0 {
                    not_done = false;
                    escape = 1;
                }
                z += 1;
            }

            byte_acc = (byte_acc << 1) + escape;
            bit_num += 1;

            if bit_num == 8 {
                sum += u64::from(byte_acc);
                byte_acc = 0;
                bit_num = 0;
            } else if x == size - 1 {
                byte_acc <<= 8 - bit_num;
                sum += u64::from(byte_acc);
                byte_acc = 0;
                bit_num = 0;
            }
            x += 1;
        }
        y += 1;
    }
    sum
}
