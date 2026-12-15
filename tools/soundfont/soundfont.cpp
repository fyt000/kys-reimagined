#include <algorithm>
#include <cstdlib>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>

#include <pybind11/numpy.h>
#include <vorbis/vorbisenc.h>

#define STB_VORBIS_NO_STDIO
#define STB_VORBIS_NO_PUSHDATA_API
#include <stb_vorbis.c>

namespace py = pybind11;

namespace
{
struct Encoder
{
    vorbis_info info{};
    vorbis_comment comments{};
    vorbis_dsp_state dsp{};
    vorbis_block block{};
    ogg_stream_state stream{};

    ~Encoder()
    {
        ogg_stream_clear(&stream);
        vorbis_block_clear(&block);
        vorbis_dsp_clear(&dsp);
        vorbis_comment_clear(&comments);
        vorbis_info_clear(&info);
    }
};

py::bytes encode(py::array_t<short, py::array::c_style> pcm, int rate, int serial, float quality)
{
    const auto samples = pcm.unchecked<1>();
    std::string output;
    {
        py::gil_scoped_release release;
        Encoder e;
        vorbis_info_init(&e.info);
        vorbis_comment_init(&e.comments);
        if (vorbis_encode_init_vbr(&e.info, 1, rate, quality) ||
            vorbis_analysis_init(&e.dsp, &e.info) || vorbis_block_init(&e.dsp, &e.block) ||
            ogg_stream_init(&e.stream, serial))
            throw std::runtime_error("Cannot initialize Vorbis encoder");

        auto flush = [&](auto pageOut) {
            ogg_page page;
            while (pageOut(&e.stream, &page))
            {
                output.append(reinterpret_cast<char*>(page.header), page.header_len);
                output.append(reinterpret_cast<char*>(page.body), page.body_len);
            }
        };
        ogg_packet id, comment, setup;
        if (vorbis_analysis_headerout(&e.dsp, &e.comments, &id, &comment, &setup))
            throw std::runtime_error("Cannot create Vorbis headers");
        for (auto packet : {&id, &comment, &setup})
            ogg_stream_packetin(&e.stream, packet);
        flush(ogg_stream_flush);

        // A final zero-length write emits the end-of-stream packet.
        for (py::ssize_t pos = 0; ; )
        {
            const int count = static_cast<int>(std::min<py::ssize_t>(4096, samples.size() - pos));
            if (count)
            {
                float* buffer = vorbis_analysis_buffer(&e.dsp, count)[0];
                for (int i = 0; i < count; ++i)
                    buffer[i] = samples(pos++) / 32768.0f;
            }
            vorbis_analysis_wrote(&e.dsp, count);
            while (vorbis_analysis_blockout(&e.dsp, &e.block) == 1)
            {
                ogg_packet packet;
                if (vorbis_analysis(&e.block, &packet) || ogg_stream_packetin(&e.stream, &packet))
                    throw std::runtime_error("Cannot encode Vorbis packet");
                flush(ogg_stream_pageout);
            }
            if (!count) break;
        }
    }
    return py::bytes(output);
}

py::tuple decode(std::string_view data)
{
    int channels, rate;
    short* samples = nullptr;
    const int frames = stb_vorbis_decode_memory(reinterpret_cast<const unsigned char*>(data.data()),
                                                static_cast<int>(data.size()), &channels, &rate, &samples);
    std::unique_ptr<short, decltype(&std::free)> buffer(samples, std::free);
    if (frames < 0 || channels != 1)
        throw std::runtime_error("Cannot decode mono Vorbis sample");
    return py::make_tuple(py::array_t<short>(frames, samples), rate);
}
}

PYBIND11_MODULE(_soundfont, module)
{
    module.def("encode", &encode);
    module.def("decode", &decode);
}
