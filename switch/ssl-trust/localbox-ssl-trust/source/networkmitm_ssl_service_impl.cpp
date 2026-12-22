/*
 * Copyright (c) Mary Guillemard <mary@mary.zone>
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms and conditions of the GNU General Public License,
 * version 2, as published by the Free Software Foundation.
 *
 * This program is distributed in the hope it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License for
 * more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */
#include "networkmitm_ssl_service_impl.hpp"
#include "networkmitm_utils.hpp"
#include "shim/ssl_shim.h"
#include <stratosphere.hpp>

namespace ams::ssl::sf::impl {
Result SslServiceImpl::CreateContext(
    const ams::ssl::sf::SslVersion &version,
    const ams::sf::ClientProcessId &client_pid,
    ams::sf::Out<ams::sf::SharedPointer<ams::ssl::sf::ISslContext>> out) {
    Service out_tmp;
    R_TRY(sslCreateContext_sfMitm(
        m_forward_service.get(), static_cast<u32>(version),
        static_cast<u64>(client_pid.GetValue()),
        static_cast<u64>(client_pid.GetValue()), std::addressof(out_tmp)));

    // LocalBox: the game's context also trusts the LocalBox CA (in addition to the built-in
    // ones, verification stays on). The CA may appear after boot, when the server makes it.
    auto ca = GetLocalBoxCa();
    if (!ca.empty()) {
        u64 certificate_id = 0;
        Result rc = sslContextImportServerPki_sfMitm(
            std::addressof(out_tmp), static_cast<u32>(CertificateFormat::Der),
            ca.data(), ca.size(), std::addressof(certificate_id));
        AMS_LOG("[%016lx] new TLS context: LocalBox CA %s (0x%x)\n",
                static_cast<u64>(m_client_info.program_id),
                R_SUCCEEDED(rc) ? "added" : "NOT added", rc.GetValue());
    } else {
        AMS_LOG("[%016lx] new TLS context: no LocalBox CA on the SD card yet\n",
                static_cast<u64>(m_client_info.program_id));
    }

    const ams::sf::cmif::DomainObjectId target_object_id{
        serviceGetObjectId(std::addressof(out_tmp))};
    out.SetValue(
        ams::sf::CreateSharedObjectEmplaced<ISslContext, SslContextImpl>(
            std::make_unique<::Service>(out_tmp), m_client_info,
            m_should_dump_traffic, m_link_type),
        target_object_id);

    R_SUCCEED();
}

Result SslServiceImpl::GetCertificates(
    const ams::sf::InArray<ams::ssl::sf::CaCertificateId> &ids,
    ams::sf::Out<u32> certificates_count,
    const ams::sf::OutBuffer &certificates) {
    R_TRY(sslGetCertificates_sfMitm(
        m_forward_service.get(),
        reinterpret_cast<const u32 *>(ids.GetPointer()), ids.GetSize(),
        certificates_count.GetPointer(), certificates.GetPointer(),
        certificates.GetSize()));

    R_TRY(PatchCertificates(ids, certificates_count, certificates));
    AMS_LOG("[%016lx] GetCertificates: LocalBox CA offered\n",
            static_cast<u64>(m_client_info.program_id));

    R_SUCCEED();
}

Result SslServiceImpl::GetCertificateBufSize(
    const ams::sf::InArray<ams::ssl::sf::CaCertificateId> &ids,
    ams::sf::Out<u32> buffer_size) {
    R_TRY(sslGetCertificateBufSize_sfMitm(
        m_forward_service.get(),
        reinterpret_cast<const u32 *>(ids.GetPointer()), ids.GetSize(),
        buffer_size.GetPointer()));

    R_TRY(PatchCertificateBufSize(ids, buffer_size));

    R_SUCCEED();
}

} // namespace ams::ssl::sf::impl
