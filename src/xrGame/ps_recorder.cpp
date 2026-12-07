////////////////////////////////////////////////////////////////////////////
//	Module 		: ps_recorder.cpp
//	Description : PS combat "flight recorder" (see ps_recorder.h)
////////////////////////////////////////////////////////////////////////////
#include "stdafx.h"
#include "ps_recorder.h"
#include "Level.h"
#include "../xrEngine/xr_object.h"

namespace ps_rec
{
	int		g_on		= 0;
	int		g_frame		= 0;
	int		g_ticks		= 0;
	float	g_radius	= 80.f;
	thread_local cover_collector*	g_cover_collector = 0;

	static xrCriticalSection	s_lock;
	static xr_vector<u16>		s_ids;
	static string256			s_ids_text = "";
	static FILE*				s_file = 0;
	static xr_string			s_buffer;
	static u32					s_last_flush = 0;

	static void open_file()
	{
		if (s_file)
			return;
		string64 stamp;
		SYSTEMTIME st;
		GetLocalTime(&st);
		xr_sprintf(stamp, "ps_rec_%04d%02d%02d_%02d%02d%02d.tsv", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
		string_path path;
		FS.update_path(path, "$app_data_root$", stamp);
		s_file = fopen(path, "ab");
		if (!s_file)
		{
			Msg("! [PS_REC] cannot open %s", path);
			return;
		}
		string1024 header;
		xr_sprintf(header, "#ps_rec\tv=1\tbuild=%s %s\tlevel=%s\tradius=%.1f\tids=%s\n", __DATE__, __TIME__,
			g_pGameLevel ? Level().name().c_str() : "-", g_radius, s_ids_text);
		fwrite(header, 1, xr_strlen(header), s_file);
		fflush(s_file);
		Msg("* [PS_REC] recording to %s", path);
	}

	static void flush_locked()
	{
		if (!s_file || s_buffer.empty())
			return;
		fwrite(s_buffer.c_str(), 1, s_buffer.size(), s_file);
		fflush(s_file);
		s_buffer.clear();
		s_last_flush = Device.dwTimeGlobal;
	}

	bool watched(u16 id, const Fvector& position)
	{
		if (!g_on)
			return false;
		if (!s_ids.empty())
			return std::binary_search(s_ids.begin(), s_ids.end(), id);
		if (!g_pGameLevel)
			return false;
		CObject* viewer = Level().CurrentEntity();
		if (!viewer)
			return false;
		return viewer->Position().distance_to_sqr(position) <= g_radius * g_radius;
	}

	bool watched(const CObject* object)
	{
		if (!g_on || !object)
			return false;
		return watched(object->ID(), object->Position());
	}

	void write(u16 id, LPCSTR type, LPCSTR format, ...)
	{
		if (!g_on)
			return;
		string4096 text;
		va_list args;
		va_start(args, format);
		int n = _vsnprintf(text, sizeof(text) - 1, format, args);
		va_end(args);
		if (n < 0)
			text[sizeof(text) - 1] = 0;
		string128 prefix;
		xr_sprintf(prefix, "%u\t%u\t%s\t", Device.dwTimeGlobal, (u32)id, type);

		s_lock.Enter();
		open_file();
		s_buffer += prefix;
		s_buffer += text;
		s_buffer += "\n";
		if (s_buffer.size() > 65536 || Device.dwTimeGlobal - s_last_flush > 1000)
			flush_locked();
		s_lock.Leave();
	}

	void set_ids(LPCSTR list)
	{
		s_lock.Enter();
		s_ids.clear();
		xr_strcpy(s_ids_text, list ? list : "");
		if (list)
		{
			LPCSTR p = list;
			while (*p)
			{
				while (*p && (*p < '0' || *p > '9'))
					++p;
				if (!*p)
					break;
				u32 value = 0;
				while (*p >= '0' && *p <= '9')
				{
					value = value * 10 + u32(*p - '0');
					++p;
				}
				if (value < 65535)
					s_ids.push_back(u16(value));
			}
		}
		std::sort(s_ids.begin(), s_ids.end());
		s_lock.Leave();
	}

	LPCSTR ids_string()
	{
		return s_ids_text;
	}

	void flush()
	{
		s_lock.Enter();
		flush_locked();
		s_lock.Leave();
	}

	void stop()
	{
		s_lock.Enter();
		flush_locked();
		if (s_file)
		{
			fclose(s_file);
			s_file = 0;
		}
		s_lock.Leave();
	}
}
