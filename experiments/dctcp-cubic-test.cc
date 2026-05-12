/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

// Based on dctcp-single-flow.cc by Vivek-anand-jain
// Added: second Cubic flow on separate sender/receiver nodes
//
// Topology:
//
//  senderL4S (n0) ──┐                       ┌── receiverL4S (n3)
//                    n2 ──── bottleneck ──── n5
//  senderCubic (n1) ─┘                       └── receiverCubic (n4)
//
//  All links: 1Gbps access, bottleneckRate on n2->n5
//  Delay: oneWayDelay on access links, ~0 on bottleneck and receiver links
//

#include <iostream>
#include <fstream>
#include <iomanip>
#include <string>
#include "ns3/core-module.h"
#include "ns3/network-module.h"
#include "ns3/applications-module.h"
#include "ns3/traffic-control-module.h"
#include "ns3/internet-module.h"
#include "ns3/internet-apps-module.h"
#include "ns3/point-to-point-module.h"

using namespace ns3;

NS_LOG_COMPONENT_DEFINE ("TcpDualFlowTest");

uint32_t g_bytesReceivedL4S = 0;
uint32_t g_bytesReceivedCubic = 0;
uint32_t g_marksObserved = 0;
uint32_t g_dropsObserved = 0;
uint32_t g_tcpSegmentSize = 1448;

Time g_lastTxL4S = Seconds (0);
Time g_lastTxCubic = Seconds (0);

void
TraceCwnd (std::ofstream* ofStream, uint32_t oldCwnd, uint32_t newCwnd)
{
  *ofStream << Simulator::Now ().GetSeconds () << " "
            << static_cast<double> (newCwnd) / g_tcpSegmentSize << std::endl;
}

void
TraceRtt (std::ofstream* ofStream, Time oldRtt, Time newRtt)
{
  *ofStream << Simulator::Now ().GetSeconds () << " "
            << newRtt.GetSeconds () * 1000 << std::endl;
}

void
TraceTxL4S (std::ofstream* ofStream, Ptr<const Packet> packet)
{
  if (g_lastTxL4S.GetSeconds() > 0)
    *ofStream << Simulator::Now ().GetSeconds () << " " << std::fixed
              << (Simulator::Now () - g_lastTxL4S).GetSeconds () << std::endl;
  g_lastTxL4S = Simulator::Now ();
}

void
TraceTxCubic (std::ofstream* ofStream, Ptr<const Packet> packet)
{
  if (g_lastTxCubic.GetSeconds() > 0)
    *ofStream << Simulator::Now ().GetSeconds () << " " << std::fixed
              << (Simulator::Now () - g_lastTxCubic).GetSeconds () << std::endl;
  g_lastTxCubic = Simulator::Now ();
}

void TraceRxL4S (Ptr<const Packet> p, const Address& a) { g_bytesReceivedL4S += p->GetSize (); }
void TraceRxCubic (Ptr<const Packet> p, const Address& a) { g_bytesReceivedCubic += p->GetSize (); }

void
TraceQueueDepth (std::ofstream* ofStream, DataRate linkRate, uint32_t oldVal, uint32_t newVal)
{
  *ofStream << Simulator::Now ().GetSeconds () << " " << std::fixed
            << static_cast<double> (newVal * 8) / (linkRate.GetBitRate () / 1000) << std::endl;
}

void TraceClassicSojourn (std::ofstream* f, Time sojourn)
{
  *f << Simulator::Now().GetSeconds() << " " << sojourn.GetSeconds() * 1000 << std::endl;
}

void TraceL4SSojourn (std::ofstream* f, Time sojourn)
{
  *f << Simulator::Now().GetSeconds() << " " << sojourn.GetSeconds() * 1000 << std::endl;
}

void TraceQueueProb (std::ofstream* f, double oldVal, double newVal)
{
  *f << Simulator::Now().GetSeconds() << " " << newVal << std::endl;
}

void TraceRetx (std::ofstream* f, Ptr<const Packet> pkt, const TcpHeader& hdr,
                const Address& local, const Address& peer, Ptr<const TcpSocketBase> sock)
{
  *f << Simulator::Now().GetSeconds() << " 1" << std::endl;
}

void
TraceMarks (std::ofstream* ofStream, Ptr<const QueueDiscItem> item, const char* reason)
{
  *ofStream << Simulator::Now ().GetSeconds () << " " << std::hex
            << item->Hash () << " " << reason << std::endl;
  g_marksObserved++;
}

void
TraceDrops (std::ofstream* ofStream, Ptr<const QueueDiscItem> item)
{
  *ofStream << Simulator::Now ().GetSeconds () << " " << std::hex
            << item->Hash () << std::endl;
  g_dropsObserved++;
}

void
TraceThroughput (std::ofstream* ofStream, Time throughputInterval)
{
  double l4s = g_bytesReceivedL4S * 8.0 / throughputInterval.GetSeconds () / 1e6;
  double cubic = g_bytesReceivedCubic * 8.0 / throughputInterval.GetSeconds () / 1e6;
  *ofStream << Simulator::Now ().GetSeconds () << " " << l4s << " " << cubic << std::endl;
  g_bytesReceivedL4S = 0;
  g_bytesReceivedCubic = 0;
  Simulator::Schedule (throughputInterval, &TraceThroughput, ofStream, throughputInterval);
}

void ConnectCwnd (std::ofstream* f, uint32_t nodeId)
{
  std::ostringstream path;
  path << "/NodeList/" << nodeId << "/$ns3::TcpL4Protocol/SocketList/0/CongestionWindow";
  Config::ConnectWithoutContext (path.str (), MakeBoundCallback (&TraceCwnd, f));
}

void ConnectRtt (std::ofstream* f, uint32_t nodeId)
{
  std::ostringstream path;
  path << "/NodeList/" << nodeId << "/$ns3::TcpL4Protocol/SocketList/0/RTT";
  Config::ConnectWithoutContext (path.str (), MakeBoundCallback (&TraceRtt, f));
}

void ConnectRx (uint32_t nodeId, void (*cb)(Ptr<const Packet>, const Address&))
{
  std::ostringstream path;
  path << "/NodeList/" << nodeId << "/ApplicationList/*/$ns3::PacketSink/Rx";
  Config::ConnectWithoutContext (path.str (), MakeCallback (cb));
}

void ConnectRetx (std::ofstream* f, uint32_t nodeId)
{
  std::ostringstream path;
  path << "/NodeList/" << nodeId << "/$ns3::TcpL4Protocol/SocketList/0/Retransmission";
  Config::ConnectWithoutContext (path.str (), MakeBoundCallback (&TraceRetx, f));
}

void
TraceRollbackAck (std::ofstream* ofStream, bool zeroToOne)
{
  // zeroToOne == true  -> 0->1 transition (rollback ACK without ECE)
  // zeroToOne == false -> 1->0 transition (rollback ACK with    ECE)
  *ofStream << Simulator::Now ().GetSeconds () << " "
            << (zeroToOne ? "0to1" : "1to0") << std::endl;
}

void
ConnectRollbackAck (std::ofstream* f, uint32_t nodeId)
{
  // Use wildcard for SocketList because the receiver may have both a listener
  // (SocketList/0) and an accepted connection socket (SocketList/1).
  std::ostringstream path;
  path << "/NodeList/" << nodeId << "/$ns3::TcpL4Protocol/SocketList/*/"
       << "CongestionOps/$ns3::TcpDctcp/RollbackAck";
  Config::ConnectWithoutContextFailSafe (path.str (),
                                          MakeBoundCallback (&TraceRollbackAck, f));
}

void
TraceDctcpAlpha (std::ofstream* ofStream, uint32_t bytesEcn, uint32_t bytesTotal, double alpha)
{
  *ofStream << Simulator::Now ().GetSeconds () << " "
            << alpha << " " << bytesEcn << " " << bytesTotal << std::endl;
}

void
ConnectDctcpAlpha (std::ofstream* f, uint32_t nodeId)
{
  std::ostringstream path;
  path << "/NodeList/" << nodeId << "/$ns3::TcpL4Protocol/SocketList/*/"
       << "CongestionOps/$ns3::TcpDctcp/CongestionEstimate";
  Config::ConnectWithoutContextFailSafe (path.str (),
                                          MakeBoundCallback (&TraceDctcpAlpha, f));
}

int
main (int argc, char *argv[])
{
  bool enablePacing = true;
  bool paceInitialWindow = false;
  bool enablePcap = true;
  bool enableEcn = true;
  bool disableDelAck = true;
  std::string tcpTypeId = "TcpDctcp";
  std::string classicTcpTypeId = "TcpCubic";
  std::string queueType = "DualPI2";
  Time simulationStopTime = Seconds (60);
  Time baseRtt = MilliSeconds (50);
  Time throughputSamplingInterval = MilliSeconds (200);
  DataRate bottleneckRate ("40Mbps");
  Time minThTarget = MilliSeconds (5);
  std::string l4sThreshold = "1ms";
  std::string outputDir = "scratch/validation";

  LogComponentEnable ("TcpDctcp", LOG_LEVEL_ALL);
  LogComponentEnable ("TcpCubic", LOG_LEVEL_ALL);
  

  ////////////////////////////////////////////////////////////
  // Override ns-3 defaults                                 //
  ////////////////////////////////////////////////////////////
  Config::SetDefault ("ns3::TcpSocket::SegmentSize", UintegerValue (g_tcpSegmentSize));
  Config::SetDefault ("ns3::TcpSocket::SndBufSize", UintegerValue (8192000));
  Config::SetDefault ("ns3::TcpSocket::RcvBufSize", UintegerValue (8192000));
  Config::SetDefault ("ns3::TcpSocket::InitialCwnd", UintegerValue (10));

  ////////////////////////////////////////////////////////////
  // command-line argument parsing                          //
  ////////////////////////////////////////////////////////////
  CommandLine cmd;
  cmd.AddValue ("enablePacing", "enable pacing", enablePacing);
  cmd.AddValue ("paceInitialWindow", "pace initial window", paceInitialWindow);
  cmd.AddValue ("enablePcap", "enable Pcap", enablePcap);
  cmd.AddValue ("enableEcn", "enable ECN", enableEcn);
  cmd.AddValue ("disableDelAck", "disable delayed ACKs", disableDelAck);
  cmd.AddValue ("baseRtt", "base RTT", baseRtt);
  cmd.AddValue ("bottleneckRate", "data rate of bottleneck", bottleneckRate);
  cmd.AddValue ("tcpTypeId", "L4S TCP TypeId (TcpDctcp, TcpPrague)", tcpTypeId);
  cmd.AddValue ("classicTcpTypeId", "Classic flow TCP TypeId (TcpCubic, TcpDctcp, ...)", classicTcpTypeId);
  cmd.AddValue ("queueType", "Queue type: RED, DualPI2 or FqCoDel", queueType);
  cmd.AddValue ("l4sThreshold", "DualPI2 L4S mark threshold", l4sThreshold);
  cmd.AddValue ("outputDir", "Output directory", outputDir);
  cmd.AddValue ("stopTime", "Simulation stop time", simulationStopTime);
  cmd.Parse (argc, argv);

  Time oneWayDelay = baseRtt / 2;
  uint64_t bitRate = bottleneckRate.GetBitRate ();
  uint32_t minThInPackets = (bitRate * minThTarget.GetSeconds ()) / (1500 * 8);

  ////////////////////////////////////////////////////////////
  // Override ns-3 defaults based on command-line arguments  //
  ////////////////////////////////////////////////////////////
  Config::SetDefault ("ns3::TcpSocketState::EnablePacing", BooleanValue (enablePacing));
  Config::SetDefault ("ns3::TcpSocketState::PaceInitialWindow", BooleanValue (paceInitialWindow));
  Config::SetDefault ("ns3::TcpSocketBase::UseEcn", StringValue ("Off"));
  Config::SetDefault ("ns3::TcpDctcp::UseEct0", BooleanValue (false));

  if (disableDelAck)
    Config::SetDefault ("ns3::TcpSocket::DelAckCount", UintegerValue (1));

  // Set default parameters for RED queue disc
  if (queueType == "RED")
    {
      Config::SetDefault ("ns3::RedQueueDisc::UseEcn", BooleanValue (enableEcn));
      Config::SetDefault ("ns3::RedQueueDisc::ARED", BooleanValue (true));
      Config::SetDefault ("ns3::RedQueueDisc::Gentle", BooleanValue (true));
      Config::SetDefault ("ns3::RedQueueDisc::UseHardDrop", BooleanValue (false));
      Config::SetDefault ("ns3::RedQueueDisc::MeanPktSize", UintegerValue (1500));
      Config::SetDefault ("ns3::RedQueueDisc::QW", DoubleValue (1));
      Config::SetDefault ("ns3::RedQueueDisc::MaxSize", QueueSizeValue (QueueSize ("2666p")));
      Config::SetDefault ("ns3::RedQueueDisc::MinTh", DoubleValue (minThInPackets));
      Config::SetDefault ("ns3::RedQueueDisc::MaxTh", DoubleValue (2 * minThInPackets));
    }

  ////////////////////////////////////////////////////////////
  // Open trace files                                       //
  ////////////////////////////////////////////////////////////
  std::ofstream l4sCwndFile  (outputDir + "/l4s-cwnd.dat");
  std::ofstream l4sRttFile   (outputDir + "/l4s-rtt.dat");
  std::ofstream l4sTxFile    (outputDir + "/l4s-tx.dat");
  std::ofstream cubicCwndFile(outputDir + "/cubic-cwnd.dat");
  std::ofstream cubicRttFile (outputDir + "/cubic-rtt.dat");
  std::ofstream cubicTxFile  (outputDir + "/cubic-tx.dat");
  std::ofstream throughputFile (outputDir + "/throughput.dat");
  std::ofstream queueDepthFile (outputDir + "/queue-depth.dat");
  std::ofstream marksFile    (outputDir + "/marks.dat");
  std::ofstream dropsFile    (outputDir + "/drops.dat");
  std::ofstream classicSojournFile (outputDir + "/classic-sojourn.dat");
  std::ofstream l4sSojournFile     (outputDir + "/l4s-sojourn.dat");
  std::ofstream probCFile    (outputDir + "/prob-classic.dat");
  std::ofstream probLFile    (outputDir + "/prob-l4s.dat");
  std::ofstream l4sRetxFile  (outputDir + "/l4s-retx.dat");
  std::ofstream cubicRetxFile(outputDir + "/cubic-retx.dat");
  std::ofstream rollbackFile (outputDir + "/l4s-rollback-ack.dat");
  std::ofstream alphaFile    (outputDir + "/l4s-alpha.dat");
  ////////////////////////////////////////////////////////////
  // Topology setup                                         //
  ////////////////////////////////////////////////////////////
  //
  //  senderL4S (n0) ──┐                       ┌── receiverL4S (n3)
  //                    n2 ──── bottleneck ──── n5
  //  senderCubic (n1) ─┘                       └── receiverCubic (n4)
  //

  NodeContainer nodes;
  nodes.Create (6);
  // n0 = senderL4S, n1 = senderCubic, n2 = routerLeft
  // n3 = receiverL4S, n4 = receiverCubic, n5 = routerRight
  InternetStackHelper stackHelper;
  stackHelper.Install (nodes);

  // Set per-node CC types
  Config::Set ("/NodeList/0/$ns3::TcpL4Protocol/SocketType",
               TypeIdValue (TypeId::LookupByName ("ns3::" + tcpTypeId)));
  Config::Set ("/NodeList/3/$ns3::TcpL4Protocol/SocketType",
               TypeIdValue (TypeId::LookupByName ("ns3::" + tcpTypeId)));
  Config::Set ("/NodeList/1/$ns3::TcpL4Protocol/SocketType",
               TypeIdValue (TypeId::LookupByName ("ns3::" + classicTcpTypeId)));
  Config::Set ("/NodeList/4/$ns3::TcpL4Protocol/SocketType",
               TypeIdValue (TypeId::LookupByName ("ns3::" + classicTcpTypeId)));

  // All links use same queue config as original: 3p DropTail
  PointToPointHelper p2p;
  p2p.SetQueue ("ns3::DropTailQueue", "MaxSize", QueueSizeValue (QueueSize ("3p")));
  p2p.SetDeviceAttribute ("DataRate", DataRateValue (DataRate ("1Gbps")));

  // Access links with delay (sender side)
  p2p.SetChannelAttribute ("Delay", TimeValue (MicroSeconds (1)));
  NetDeviceContainer devL4StoR   = p2p.Install (nodes.Get (0), nodes.Get (2));  // n0 -- n2
  NetDeviceContainer devCubictoR = p2p.Install (nodes.Get (1), nodes.Get (2));  // n1 -- n2

  // Access links without delay (receiver side)
  p2p.SetChannelAttribute ("Delay", TimeValue (MicroSeconds (1)));
  NetDeviceContainer devRtoL4S   = p2p.Install (nodes.Get (5), nodes.Get (3));  // n5 -- n3
  NetDeviceContainer devRtoCubic = p2p.Install (nodes.Get (5), nodes.Get (4));  // n5 -- n4

  // Bottleneck link
  p2p.SetChannelAttribute ("Delay", TimeValue (oneWayDelay));
  NetDeviceContainer devBottleneck = p2p.Install (nodes.Get (2), nodes.Get (5)); // n2 -- n5

  // Limit bandwidth on the bottleneck (same approach as original)
  Ptr<PointToPointNetDevice> bottleneckDev =
    devBottleneck.Get (0)->GetObject<PointToPointNetDevice> ();
  bottleneckDev->SetAttribute ("DataRate", DataRateValue (bottleneckRate));

  ////////////////////////////////////////////////////////////
  // Traffic control                                        //
  ////////////////////////////////////////////////////////////
  TrafficControlHelper tch;
  if (queueType == "DualPI2")
    {
      tch.SetRootQueueDisc ("ns3::DualPi2QueueDisc",
                            "L4SMarkThreshold", TimeValue (Time (l4sThreshold)));
      tch.Install (devBottleneck.Get (0));

      TrafficControlHelper tchPfifo;
      tchPfifo.SetRootQueueDisc ("ns3::PfifoFastQueueDisc");
      tchPfifo.Install (devBottleneck.Get (1));
      tchPfifo.Install (devL4StoR);
      tchPfifo.Install (devCubictoR);
      tchPfifo.Install (devRtoL4S);
      tchPfifo.Install (devRtoCubic);
    }
  else if (queueType == "FqCoDel")
    {
      Config::SetDefault ("ns3::FqCoDelQueueDisc::UseEcn", BooleanValue (enableEcn));
      Config::SetDefault ("ns3::FqCoDelQueueDisc::CeThreshold", TimeValue (Time (l4sThreshold)));
      Config::SetDefault ("ns3::FqCoDelQueueDisc::UseL4s", BooleanValue (true));
      tch.SetRootQueueDisc ("ns3::FqCoDelQueueDisc");
      tch.Install (devBottleneck.Get (0));

      TrafficControlHelper tchPfifo;
      tchPfifo.SetRootQueueDisc ("ns3::PfifoFastQueueDisc");
      tchPfifo.Install (devBottleneck.Get (1));
      tchPfifo.Install (devL4StoR);
      tchPfifo.Install (devCubictoR);
      tchPfifo.Install (devRtoL4S);
      tchPfifo.Install (devRtoCubic);
    }
  else
    {
      tch.SetRootQueueDisc ("ns3::RedQueueDisc");
      tch.SetQueueLimits ("ns3::DynamicQueueLimits", "HoldTime", StringValue ("1ms"));
      tch.Install (devL4StoR);
      tch.Install (devCubictoR);
      tch.Install (devRtoL4S);
      tch.Install (devRtoCubic);
      tch.Install (devBottleneck);
    }

  ////////////////////////////////////////////////////////////
  // IP addressing                                          //
  ////////////////////////////////////////////////////////////
  Ipv4AddressHelper ipv4;

  ipv4.SetBase ("10.1.1.0", "255.255.255.0");
  ipv4.Assign (devL4StoR);

  ipv4.SetBase ("10.1.2.0", "255.255.255.0");
  ipv4.Assign (devCubictoR);

  ipv4.SetBase ("10.1.3.0", "255.255.255.0");
  ipv4.Assign (devBottleneck);

  ipv4.SetBase ("10.1.4.0", "255.255.255.0");
  Ipv4InterfaceContainer ifL4Srcv = ipv4.Assign (devRtoL4S);

  ipv4.SetBase ("10.1.5.0", "255.255.255.0");
  Ipv4InterfaceContainer ifCubicrcv = ipv4.Assign (devRtoCubic);

  Ipv4GlobalRoutingHelper::PopulateRoutingTables ();

  ////////////////////////////////////////////////////////////
  // Application setup                                      //
  ////////////////////////////////////////////////////////////

  // L4S flow: n0 -> n3
  uint16_t portL4S = 5000;
  BulkSendHelper l4sSendHelper ("ns3::TcpSocketFactory", Address ());
  l4sSendHelper.SetAttribute ("MaxBytes", UintegerValue (7500000000));
  l4sSendHelper.SetAttribute ("Remote",
    AddressValue (InetSocketAddress (ifL4Srcv.GetAddress (1), portL4S)));
  ApplicationContainer l4sSendApp = l4sSendHelper.Install (nodes.Get (0));
  l4sSendApp.Start (MilliSeconds (1));
  l4sSendApp.Stop (simulationStopTime - Seconds (1));

  PacketSinkHelper l4sSinkHelper ("ns3::TcpSocketFactory",
    InetSocketAddress (Ipv4Address::GetAny (), portL4S));
  ApplicationContainer l4sSinkApp = l4sSinkHelper.Install (nodes.Get (3));
  l4sSinkApp.Start (MilliSeconds (1));
  l4sSinkApp.Stop (simulationStopTime - Seconds (0.5));

  // Cubic flow: n1 -> n4
  uint16_t portCubic = 5001;
  BulkSendHelper cubicSendHelper ("ns3::TcpSocketFactory", Address ());
  cubicSendHelper.SetAttribute ("MaxBytes", UintegerValue (7500000000));
  cubicSendHelper.SetAttribute ("Remote",
    AddressValue (InetSocketAddress (ifCubicrcv.GetAddress (1), portCubic)));
  ApplicationContainer cubicSendApp = cubicSendHelper.Install (nodes.Get (1));
  cubicSendApp.Start (MilliSeconds (1));
  cubicSendApp.Stop (simulationStopTime - Seconds (1));

  PacketSinkHelper cubicSinkHelper ("ns3::TcpSocketFactory",
    InetSocketAddress (Ipv4Address::GetAny (), portCubic));
  ApplicationContainer cubicSinkApp = cubicSinkHelper.Install (nodes.Get (4));
  cubicSinkApp.Start (MilliSeconds (1));
  cubicSinkApp.Stop (simulationStopTime - Seconds (0.5));

  ////////////////////////////////////////////////////////////
  // Setup traces                                           //
  ////////////////////////////////////////////////////////////

  // Queue traces on bottleneck
  Ptr<TrafficControlLayer> tc = nodes.Get (2)->GetObject<TrafficControlLayer> ();
  Ptr<QueueDisc> qd = tc->GetRootQueueDiscOnDevice (devBottleneck.Get (0));

  if (qd)
    {
      qd->TraceConnectWithoutContext ("BytesInQueue",
        MakeBoundCallback (&TraceQueueDepth, &queueDepthFile, bottleneckRate));
      qd->TraceConnectWithoutContext ("Mark",
        MakeBoundCallback (&TraceMarks, &marksFile));
      qd->TraceConnectWithoutContext ("Drop",
        MakeBoundCallback (&TraceDrops, &dropsFile));
    }

  Ptr<DualPi2QueueDisc> dualQ = DynamicCast<DualPi2QueueDisc>(qd);
  if (dualQ)
  {
      dualQ->TraceConnectWithoutContext("ClassicSojournTime",
          MakeBoundCallback(&TraceClassicSojourn, &classicSojournFile));
      dualQ->TraceConnectWithoutContext("L4sSojournTime",
          MakeBoundCallback(&TraceL4SSojourn, &l4sSojournFile));
      dualQ->TraceConnectWithoutContext("ProbC", 
          MakeBoundCallback(&TraceQueueProb, &probCFile));
      dualQ->TraceConnectWithoutContext("ProbL", 
          MakeBoundCallback(&TraceQueueProb, &probLFile));
  }

  // TX traces on sender access links
  Ptr<PointToPointNetDevice> ptxL4S =
    devL4StoR.Get (0)->GetObject<PointToPointNetDevice> ();
  ptxL4S->TraceConnectWithoutContext ("PhyTxBegin",
    MakeBoundCallback (&TraceTxL4S, &l4sTxFile));

  Ptr<PointToPointNetDevice> ptxCubic =
    devCubictoR.Get (0)->GetObject<PointToPointNetDevice> ();
  ptxCubic->TraceConnectWithoutContext ("PhyTxBegin",
    MakeBoundCallback (&TraceTxCubic, &cubicTxFile));

  // Scheduled TCP traces (after sockets are created)
  Simulator::Schedule (MilliSeconds (1) + TimeStep (1), &ConnectCwnd, &l4sCwndFile, (uint32_t)0);
  Simulator::Schedule (MilliSeconds (1) + TimeStep (1), &ConnectRtt, &l4sRttFile, (uint32_t)0);
  Simulator::Schedule (MilliSeconds (1) + TimeStep (1), &ConnectRx, (uint32_t)3, &TraceRxL4S);
  Simulator::Schedule (MilliSeconds (1) + TimeStep (1), &ConnectRetx, &l4sRetxFile, (uint32_t)0);
  // Rollback ACKs are emitted by the *receiver* (n3) when it transitions CE state
  Simulator::Schedule (MilliSeconds (500), &ConnectRollbackAck, &rollbackFile, (uint32_t)3);
  // Alpha is computed at the *sender* (n0) in PktsAcked
  Simulator::Schedule (MilliSeconds (500), &ConnectDctcpAlpha, &alphaFile, (uint32_t)0);

  Simulator::Schedule (MilliSeconds (1) + TimeStep (1), &ConnectCwnd, &cubicCwndFile, (uint32_t)1);
  Simulator::Schedule (MilliSeconds (1) + TimeStep (1), &ConnectRtt, &cubicRttFile, (uint32_t)1);
  Simulator::Schedule (MilliSeconds (1) + TimeStep (1), &ConnectRx, (uint32_t)4, &TraceRxCubic);
  Simulator::Schedule (MilliSeconds (1) + TimeStep (1), &ConnectRetx, &cubicRetxFile, (uint32_t)1);

  Simulator::Schedule (throughputSamplingInterval, &TraceThroughput,
                       &throughputFile, throughputSamplingInterval);

  if (enablePcap)
    {
      // Captura apenas nos senders (servidores) — ACKs chegam aqui na direção reversa.
      // Saída: <outputDir>/sender-{l4s,cubic}-<node>-<dev>.pcap
      p2p.EnablePcap (outputDir + "/sender-l4s",   devL4StoR.Get (0),   false);
      p2p.EnablePcap (outputDir + "/sender-cubic", devCubictoR.Get (0), false);
    }

  ////////////////////////////////////////////////////////////
  // Print config                                           //
  ////////////////////////////////////////////////////////////
  std::cout << "=== Configuration ===" << std::endl
            << "  L4S TCP:     " << tcpTypeId << std::endl
            << "  Classic TCP: " << classicTcpTypeId << std::endl
            << "  Queue:       " << queueType << std::endl
            << "  Bottleneck:  " << bottleneckRate << std::endl
            << "  Base RTT:    " << baseRtt.As (Time::MS) << std::endl
            << "  Pacing:      " << (enablePacing ? "on" : "off") << std::endl
            << "  DelAck:      " << (disableDelAck ? "disabled" : "enabled") << std::endl;
  if (queueType == "DualPI2")
    std::cout << "  L4S thresh:  " << l4sThreshold << std::endl;
  std::cout << "  Duration:    " << simulationStopTime.As (Time::S) << std::endl
            << "  Output:      " << outputDir << "/" << std::endl
            << "====================" << std::endl;

  ////////////////////////////////////////////////////////////
  // Run                                                    //
  ////////////////////////////////////////////////////////////
  Simulator::Stop (simulationStopTime);
  Simulator::Run ();

  l4sCwndFile.close ();
  l4sRttFile.close ();
  l4sTxFile.close ();
  cubicCwndFile.close ();
  cubicRttFile.close ();
  cubicTxFile.close ();
  throughputFile.close ();
  queueDepthFile.close ();
  marksFile.close ();
  dropsFile.close ();
  classicSojournFile.close();
  l4sSojournFile.close();
  probCFile.close();
  probLFile.close();
  l4sRetxFile.close();
  cubicRetxFile.close();
  rollbackFile.close();
  alphaFile.close();

  std::cout << "\nResults: marks=" << g_marksObserved
            << " drops=" << g_dropsObserved << std::endl;

  Simulator::Destroy ();
  return 0;
}