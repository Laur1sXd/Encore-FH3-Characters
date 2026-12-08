use std::{env, fs, path::{Path, PathBuf}, sync::Arc};

use encore_avatar::{avatar::{Cache, Look}, editor::{data::{Data, Paths}, edit, work::head_portrait}, pack::Folder};
use encore_fh2_driver::{Games, export, package, swatch, texture, zipr};

fn main() -> Result<(), String> {
    let mut args: Vec<PathBuf> = env::args_os().skip(1).map(PathBuf::from).collect();
    let portraits_only = args.first().is_some_and(|arg| arg.as_os_str() == "--portraits-only");
    let models_only = args.first().is_some_and(|arg| arg.as_os_str() == "--models-only");
    if portraits_only || models_only {
        args.remove(0);
    }
    let (pack, fh2, fh3, output, cached) = match args.as_slice() {
        [pack, fh2, fh3, output] => (pack, fh2, fh3, output, None),
        [pack, fh2, fh3, output, cached] => (pack, fh2, fh3, output, Some(cached)),
        _ => return Err("Usage: fh3_lineup [--portraits-only | --models-only] <encore pack> <FH2 Mount> <FH3 Mount> <output folder> [identical appearance build]".into()),
    };
    fs::create_dir_all(output).map_err(|e| e.to_string())?;
    let data = Data::load(Paths { pack: pack.clone(), avatar: output.join("unused.bin") }, Arc::new(Folder::open(pack)?))?;
    let games = Games { fh2: fh2.clone(), fh3: Some(fh3.clone()) };
    let mut seed = 0x454e434f52454648_u64;
    let mut random = || {
        // SplitMix64. Fixed seed pins one first-open lineup across runs.
        seed = seed.wrapping_add(0x9e3779b97f4a7c15);
        let mut n = seed;
        n = (n ^ (n >> 30)).wrapping_mul(0xbf58476d1ce4e5b9);
        n = (n ^ (n >> 27)).wrapping_mul(0x94d049bb133111eb);
        ((n ^ (n >> 31)) >> 32) as u32
    };
    let men = data.random.generate(&data.toc, 1, 50, &mut random)?;
    let women = data.random.generate(&data.toc, 2, 50, &mut random)?;
    let mut men = men.into_iter();
    let mut women = women.into_iter();
    let donor = fh3.join("media/UI/textures/Anthem.zip");
    let drivers = fh3.join("media/drivers/Drivers.xml");
    let original_xml = fs::read_to_string(&drivers).map_err(|e| e.to_string())?;
    let (xml_begin, xml_end) = original_xml.split_once("</Drivers>").ok_or("malformed FH3 Drivers.xml")?;
    let stock = ["FD1", "FD2", "FD3", "FD4", "FD5", "FD6", "FD7",
                 "MD1", "MD2", "MD3", "MD4", "MD5", "MD6", "MD7", "OD", "CE"];
    if xml_begin.lines().filter(|line| line.trim_start().starts_with("<Driver "))
        .zip(stock).any(|(line, name)| !line.contains(&format!("Name=\"{name}\"")))
        || xml_begin.matches("<Driver ").count() != stock.len() {
        return Err("Unexpected stock driver order in FH3's Drivers.xml".into());
    }
    let mut xml = xml_begin.to_string();
    let mut headers = Vec::new();
    for size in ["Small", "Large"] {
        let member = format!("CharacterCustomisation/CharacterHeadshots/{size}/Character_0.swatchbin");
        let stock = zipr::read_member(&donor, &member)?;
        let (header, _) = swatch::read(&stock)?;
        if header.tile_mode() != 13 || header.mips != 1 {
            return Err(format!("Unexpected FH3 {size} headshot layout"));
        }
        headers.push(header);
    }

    for page in 0..20 {
        for column in 0..5 {
            let female = column >= if page % 2 == 0 { 3 } else { 2 };
            let mut manifest = if female { women.next() } else { men.next() }.ok_or("missing generated avatar")?;
            edit::strip(&mut manifest, 0x1fc0);
            let index = page * 5 + column;
            let name = format!("encore{:03}", index + 1);
            let animation = if female { "female" } else { "male" };
            let opponent = format!("{name}_ai");
            xml += &format!("    <Driver Name=\"{name}\", PlayerVersion=\"{name}\", NonPlayerVersion=\"{opponent}\", AnimationPath=\"{animation}\"/>\n");
            let look = Look::default();
            if !portraits_only {
                let avatar = export::from_editor(&data, &manifest, &look)?.avatar()?;
                let models = package::build_fh3(&games, avatar, &name, female, cached.map(PathBuf::as_path))
                    .map_err(|error| format!("{name}: {error}"))?;
                save(output, &format!("{name}.zip"), &models.base.player)?;
                save(output, &format!("{opponent}.zip"), &models.base.opponent)?;
                save(output, &format!("{name}_cinematic.zip"), &models.base.cinematic)?;
                if let Some(mountain) = models.mountain {
                    save(output, &format!("{name}_mountain.zip"), &mountain.player)?;
                    save(output, &format!("{opponent}_mountain.zip"), &mountain.opponent)?;
                    save(output, &format!("{name}_mountain_cinematic.zip"), &mountain.cinematic)?;
                }
            }
            if models_only {
                println!("{name}: built FH3 driver and cutscene bodies");
                continue;
            }
            let mut cache = Cache::default();
            for ((size, scale), template) in [("small", 2), ("large", 3)].into_iter().zip(&headers) {
                let mut header = *template;
                header.guid = *b"EncoreFH3HDShot!";
                header.guid[14] = index as u8 + 1;
                header.guid[15] = u8::from(size == "large");
                let width = usize::from(header.w) * scale;
                let height = usize::from(header.h) * scale;
                let pixels = head_portrait(&data, &mut cache, &manifest, &look, width, height);
                let fmt = header.fmt();
                let blocks = texture::encode_mip(fmt, &pixels, width, height, size == "large")?;
                let baked = swatch::Texture { fmt, w: width, h: height, mips: vec![blocks] };
                let swatch = swatch::write(&baked, &header)?;
                let (_, round_trip) = swatch::read(&swatch)?;
                if baked.mips != round_trip.mips {
                    return Err(format!("Tiling changed the pixels for {name} {size}"));
                }
                save(output, &format!("{name}_{size}.swatchbin"), &swatch)?;
            }
            println!("{name}: page {}, position {}, {}", page + 1, column + 1, if female { "female" } else { "male" });
        }
    }
    xml += "</Drivers>";
    xml += xml_end;
    save(output, "Drivers.xml", xml.as_bytes())?;
    Ok(())
}

fn save(output: &Path, name: &str, bytes: &[u8]) -> Result<(), String> {
    fs::write(output.join(name), bytes).map_err(|e| format!("{name}: {e}"))
}

